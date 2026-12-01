/*
 * hmi_bridge.c - UART HMI <-> daemon HTTP bridge
 *
 * Reads framed requests from a UART (NOT the console), validates them,
 * forwards them to the control daemon's loopback HTTP API with
 * source = "UART_HMI", and returns framed replies.
 *
 * Frame: 0x7E | LEN(u16 LE) | TYPE | SEQ | JSON payload | CRC16 (u16 LE)
 *   LEN  = bytes of TYPE+SEQ+payload (2..1026)
 *   CRC  = CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) over LEN..payload
 * See hmi/protocol.md.
 *
 * Build: gcc -O2 -Wall -Wextra -std=gnu11 -o hmi_bridge hmi_bridge.c -lm
 * Run:   hmi_bridge -d /dev/ttyPS1 [-b 115200] [-a 127.0.0.1] [-p 8080] -k /etc/poultryd/token_hmi [-v]
 *
 * No third-party dependencies (own tiny HTTP client + flat JSON parser).
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define SOF            0x7E
#define MAX_PAYLOAD    8192
#define MAX_BODY       (MAX_PAYLOAD + 2)
#define SRC            "UART_HMI"
#define INTERBYTE_MS   200
#define HTTP_TMO_S     2
#define HTTP_RESP_MAX  12288

/* message types */
enum {
    T_GET_STATE = 0x01, T_STATE = 0x02,
    T_GET_SETTINGS = 0x03, T_SETTINGS = 0x04,
    T_SET_SETTINGS = 0x05, T_COMMAND = 0x06,
    T_ACK = 0x07, T_PING = 0x08
};
/* ack status codes */
enum {
    S_OK = 0, S_BAD_PAYLOAD = 1, S_OUT_OF_RANGE = 2, S_RATE_LIMITED = 3,
    S_DAEMON_DOWN = 4, S_DAEMON_ERR = 5, S_UNKNOWN_TYPE = 6
};

static volatile sig_atomic_t g_stop = 0;
static const char *g_host = "127.0.0.1";
static int g_port = 8080;
static char g_token[128];
static int g_verbose = 0;

static struct { unsigned rx_ok, bad_crc, bad_len, rate_limited, http_err; } st;

static void logf_(const char *fmt, ...)
{
    if (!g_verbose) return;
    va_list ap; va_start(ap, fmt);
    fputs("hmi_bridge: ", stderr); vfprintf(stderr, fmt, ap); fputc('\n', stderr);
    va_end(ap);
}

static double now_s(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* ---------------------------------------------------------------- CRC16 */
static uint16_t crc16_update(uint16_t crc, const uint8_t *d, size_t n)
{
    while (n--) {
        crc ^= (uint16_t)(*d++) << 8;
        for (int i = 0; i < 8; i++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

/* ----------------------------------------------------------- rate limit */
typedef struct { double tokens, rate, cap, last; } bucket_t;
static void bucket_init(bucket_t *b, double rate, double cap)
{ b->tokens = cap; b->rate = rate; b->cap = cap; b->last = now_s(); }
static int bucket_take(bucket_t *b)
{
    double t = now_s();
    b->tokens += (t - b->last) * b->rate; b->last = t;
    if (b->tokens > b->cap) b->tokens = b->cap;
    if (b->tokens >= 1.0) { b->tokens -= 1.0; return 1; }
    return 0;
}
static bucket_t g_rd, g_wr;   /* read: 20/s burst 20, write: 5/s burst 10 */

/* --------------------------------------------------------- frame parser */
enum { P_SOF, P_LEN0, P_LEN1, P_BODY, P_CRC0, P_CRC1 };
typedef struct {
    int state; uint16_t len, got;
    uint8_t lenb[2], crcb[2], body[MAX_BODY];
    double last_byte;
} parser_t;

/* returns 1 = frame ready, 0 = need more, -1 = CRC error, -2 = bad length */
static int parser_feed(parser_t *p, uint8_t c)
{
    switch (p->state) {
    case P_SOF:  if (c == SOF) p->state = P_LEN0; return 0;
    case P_LEN0: p->lenb[0] = c; p->state = P_LEN1; return 0;
    case P_LEN1:
        p->lenb[1] = c;
        p->len = (uint16_t)(p->lenb[0] | (p->lenb[1] << 8));
        if (p->len < 2 || p->len > MAX_BODY) { p->state = P_SOF; return -2; }
        p->got = 0; p->state = P_BODY; return 0;
    case P_BODY:
        p->body[p->got++] = c;
        if (p->got == p->len) p->state = P_CRC0;
        return 0;
    case P_CRC0: p->crcb[0] = c; p->state = P_CRC1; return 0;
    case P_CRC1: {
        p->crcb[1] = c; p->state = P_SOF;
        uint16_t crc = crc16_update(0xFFFF, p->lenb, 2);
        crc = crc16_update(crc, p->body, p->len);
        return (crc == (uint16_t)(p->crcb[0] | (p->crcb[1] << 8))) ? 1 : -1;
    }
    }
    p->state = P_SOF; return 0;
}

/* --------------------------------------------------------------- sending */
static void write_all(int fd, const uint8_t *b, size_t n)
{
    while (n) {
        ssize_t w = write(fd, b, n);
        if (w < 0) { if (errno == EINTR) continue;
            if (errno == EAGAIN) { struct pollfd p = { fd, POLLOUT, 0 }; poll(&p, 1, 100); continue; }
            return; }
        b += w; n -= (size_t)w;
    }
}

static void send_frame(int fd, uint8_t type, uint8_t seq, const char *payload, size_t plen)
{
    static uint8_t buf[1 + 2 + MAX_BODY + 2];
    if (plen > MAX_PAYLOAD) plen = 0;
    uint16_t len = (uint16_t)(plen + 2);
    buf[0] = SOF; buf[1] = len & 0xFF; buf[2] = len >> 8;
    buf[3] = type; buf[4] = seq;
    if (plen) memcpy(buf + 5, payload, plen);
    uint16_t crc = crc16_update(0xFFFF, buf + 1, (size_t)len + 2);
    buf[5 + plen] = crc & 0xFF; buf[6 + plen] = crc >> 8;
    write_all(fd, buf, 7 + plen);
}

static void send_ack(int fd, uint8_t req_type, uint8_t seq, int status, const char *msg)
{
    char j[160];
    int n = snprintf(j, sizeof j, "{\"ack\":%u,\"status\":%d,\"msg\":\"%s\"}", req_type, status, msg);
    send_frame(fd, T_ACK, seq, j, (size_t)n);
}

/* ------------------------------------------------- flat JSON (no nesting) */
typedef enum { J_STR, J_NUM, J_BOOL, J_NULL } jtype_t;
typedef struct { char key[24]; jtype_t t; char s[32]; double n; } kv_t;
#define MAX_KV 16

static const char *skipws(const char *p)
{ while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++; return p; }

static int parse_str(const char **pp, char *out, size_t cap)
{
    const char *p = *pp; size_t n = 0;
    if (*p != '"') return -1;
    for (p++; *p && *p != '"'; p++) {
        if (*p == '\\' || (unsigned char)*p < 0x20 || n + 1 >= cap) return -1;
        out[n++] = *p;
    }
    if (*p != '"') return -1;
    out[n] = 0; *pp = p + 1; return 0;
}

static int json_flat(const char *s, kv_t *kv, int *cnt)
{
    const char *p = skipws(s);
    *cnt = 0;
    if (*p != '{') return -1;
    p = skipws(p + 1);
    if (*p == '}') return *skipws(p + 1) ? -1 : 0;
    for (;;) {
        if (*cnt >= MAX_KV) return -1;
        kv_t *e = &kv[*cnt]; memset(e, 0, sizeof *e);
        p = skipws(p);
        if (parse_str(&p, e->key, sizeof e->key)) return -1;
        p = skipws(p); if (*p != ':') return -1;
        p = skipws(p + 1);
        if (*p == '"') { e->t = J_STR; if (parse_str(&p, e->s, sizeof e->s)) return -1; }
        else if (!strncmp(p, "true", 4))  { e->t = J_BOOL; e->n = 1; p += 4; }
        else if (!strncmp(p, "false", 5)) { e->t = J_BOOL; e->n = 0; p += 5; }
        else if (!strncmp(p, "null", 4))  { e->t = J_NULL; p += 4; }
        else {
            /* JSON number characters only: rejects hex (0x10), inf, nan */
            char tok[32]; size_t tl = 0;
            while (*p && strchr("0123456789+-.eE", *p)) {
                if (tl + 1 >= sizeof tok) return -1;
                tok[tl++] = *p++;
            }
            tok[tl] = 0;
            char *end;
            double v = strtod(tok, &end);
            if (tl == 0 || *end || !isfinite(v)) return -1;
            e->t = J_NUM; e->n = v;
        }
        for (int i = 0; i < *cnt; i++) if (!strcmp(kv[i].key, e->key)) return -1; /* dup */
        (*cnt)++;
        p = skipws(p);
        if (*p == ',') { p++; continue; }
        if (*p == '}') return *skipws(p + 1) ? -1 : 0;
        return -1;
    }
}

static const kv_t *kv_find(const kv_t *kv, int n, const char *k)
{ for (int i = 0; i < n; i++) if (!strcmp(kv[i].key, k)) return &kv[i]; return NULL; }


/* ------------------------------------------------------------ validation */

static int valid_mode(const char *m)
{ return !strcmp(m, "AUTO") || !strcmp(m, "MANUAL_ON") || !strcmp(m, "MANUAL_OFF"); }

static int read_token_file(const char *path)
{
    struct stat st;
    FILE *f;
    size_t n;
    if (!path || stat(path, &st) || !S_ISREG(st.st_mode) || (st.st_mode & 0777) != 0600)
        return -1;
    f = fopen(path, "r");
    if (!f) return -1;
    n = fread(g_token, 1, sizeof g_token - 1, f);
    if (ferror(f)) { fclose(f); return -1; }
    fclose(f);
    while (n && (g_token[n-1] == '\n' || g_token[n-1] == '\r' || g_token[n-1] == ' ' || g_token[n-1] == '\t')) n--;
    g_token[n] = 0;
    return (n >= 32) ? 0 : -1;
}

/* Builds sanitized daemon JSON from HMI settings. Returns S_* and *msg. */
static int build_settings(const kv_t *kv, int n, char *out, size_t cap, const char **msg)
{
    (void)kv; (void)n; (void)out; (void)cap;
    *msg = "settings v2 requires a complete document and base_version; legacy partial write refused";
    return S_BAD_PAYLOAD;
}


static int only_keys(const kv_t *kv, int n, const char *const *allowed)
{
    for (int i = 0; i < n; i++) {
        int ok = 0;
        for (int j = 0; allowed[j]; j++) if (!strcmp(kv[i].key, allowed[j])) ok = 1;
        if (!ok) return 0;
    }
    return 1;
}

/* Canonical contract commands. Source is never supplied by the payload; the daemon
 * binds it from the token configured for UART_HMI. */
static int build_command(const kv_t *kv, int n, char *out, size_t cap, const char **msg)
{
    static const char *const k_cmd[] = { "cmd", NULL };
    static const char *const k_value[] = { "cmd", "value", NULL };
    static const char *const k_fan[] = { "cmd", "channel", "value", "duration_s", NULL };
    static const char *const k_feeder[] = { "cmd", "channel", "value", NULL };
    const kv_t *c = kv_find(kv, n, "cmd");
    const kv_t *v = kv_find(kv, n, "value");
    const kv_t *ch = kv_find(kv, n, "channel");
    int duration = 14400;
    const kv_t *d = kv_find(kv, n, "duration_s");
    if (!c || c->t != J_STR) { *msg = "missing cmd"; return S_BAD_PAYLOAD; }

    if (!strcmp(c->s, "set_fan_mode")) {
        if (!only_keys(kv, n, k_fan) || !ch || ch->t != J_STR || strncmp(ch->s, "fan", 3) ||
            atoi(ch->s + 3) < 1 || atoi(ch->s + 3) > 16 || !v || v->t != J_STR || !valid_mode(v->s)) {
            *msg = "set_fan_mode requires channel fan1..fan16 and MANUAL_ON or MANUAL_OFF";
            return S_BAD_PAYLOAD;
        }
        if (d) {
            if (d->t != J_NUM || d->n < 1 || d->n > 14400 || d->n != floor(d->n)) {
                *msg = "duration_s must be 1..14400"; return S_OUT_OF_RANGE;
            }
            duration = (int)d->n;
        }
        snprintf(out, cap, "{\"cmd\":\"set_fan_mode\",\"channel\":\"%s\",\"value\":\"%s\",\"duration_s\":%d}", ch->s, v->s, duration);
    } else if (!strcmp(c->s, "set_feeder")) {
        static const char *const feeder_names[] = { "main_feeder", "feed_line1", "feed_line2", "feed_line3", "feed_line4", NULL };
        int valid = 0;
        if (ch && ch->t == J_STR && v && v->t == J_STR &&
            (!strcmp(v->s, "ON") || !strcmp(v->s, "OFF")))
            for (int i = 0; feeder_names[i]; i++) if (!strcmp(ch->s, feeder_names[i])) valid = 1;
        if (!only_keys(kv, n, k_feeder) || !valid) {
            *msg = "set_feeder requires channel main_feeder or feed_line1..4 and value ON or OFF";
            return S_BAD_PAYLOAD;
        }
        snprintf(out, cap, "{\"cmd\":\"set_feeder\",\"channel\":\"%s\",\"value\":\"%s\"}", ch->s, v->s);
    } else if (!strcmp(c->s, "set_light_mode")) {
        if (!only_keys(kv, n, k_value) || !v || v->t != J_STR ||
            (strcmp(v->s, "AUTO") && strcmp(v->s, "ON") && strcmp(v->s, "OFF"))) {
            *msg = "set_light_mode value must be AUTO, ON or OFF"; return S_BAD_PAYLOAD;
        }
        snprintf(out, cap, "{\"cmd\":\"set_light_mode\",\"value\":\"%s\"}", v->s);
    } else if (!strcmp(c->s, "ack_alarm")) {
        if (!only_keys(kv, n, k_value) || !v || v->t != J_STR) { *msg = "ack_alarm requires value"; return S_BAD_PAYLOAD; }
        snprintf(out, cap, "{\"cmd\":\"ack_alarm\",\"value\":\"%s\"}", v->s);
    } else if (!strcmp(c->s, "mute_alarm")) {
        if (!only_keys(kv, n, k_value) || !v || v->t != J_NUM || v->n < 0 || v->n > 1440 || v->n != floor(v->n)) {
            *msg = "mute_alarm value must be 0..1440 minutes"; return S_OUT_OF_RANGE;
        }
        snprintf(out, cap, "{\"cmd\":\"mute_alarm\",\"value\":%d}", (int)v->n);
    } else if (!strcmp(c->s, "sync_clock")) {
        if (!only_keys(kv, n, k_value) || !v || v->t != J_NUM || v->n < 1735689600 || v->n > 4102444799 || v->n != floor(v->n)) {
            *msg = "sync_clock value must be an epoch second in supported range"; return S_OUT_OF_RANGE;
        }
        snprintf(out, cap, "{\"cmd\":\"sync_clock\",\"value\":%.0f}", v->n);
    } else {
        static const char *const simple[] = { "gen_start", "gen_stop", "reset_power", NULL };
        int allowed = 0;
        for (int i = 0; simple[i]; i++) if (!strcmp(c->s, simple[i])) allowed = 1;
        if (!allowed || !only_keys(kv, n, k_cmd)) { *msg = "unsupported canonical command"; return S_BAD_PAYLOAD; }
        snprintf(out, cap, "{\"cmd\":\"%s\"}", c->s);
    }
    return S_OK;
}

/* ------------------------------------------------------------ HTTP client */
/* returns 0 on transport success (status in *code), -1 on failure */
static int http_req(const char *method, const char *path, const char *body,
                    int *code, char *resp, size_t cap)
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)g_port) };
    if (inet_pton(AF_INET, g_host, &a.sin_addr) != 1) return -1;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    struct timeval tv = { HTTP_TMO_S, 0 };
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    if (connect(s, (struct sockaddr *)&a, sizeof a) < 0) { close(s); return -1; }

    char req[1536];
    size_t bl = body ? strlen(body) : 0;
    int n = snprintf(req, sizeof req,
        "%s %s HTTP/1.0\r\nHost: %s\r\nX-Auth-Token: %s\r\n"
        "Content-Type: application/json\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n%s",
        method, path, g_host, g_token, bl, body ? body : "");
    if (n <= 0 || (size_t)n >= sizeof req) { close(s); return -1; }
    write_all(s, (const uint8_t *)req, (size_t)n);

    static char raw[HTTP_RESP_MAX];
    size_t got = 0;
    for (;;) {
        ssize_t r = recv(s, raw + got, sizeof raw - 1 - got, 0);
        if (r <= 0) break;
        got += (size_t)r;
        if (got >= sizeof raw - 1) break;
    }
    close(s);
    raw[got] = 0;
    if (got < 12 || strncmp(raw, "HTTP/", 5)) return -1;
    const char *sp = strchr(raw, ' ');
    if (!sp) return -1;
    *code = atoi(sp + 1);
    const char *b = strstr(raw, "\r\n\r\n");
    size_t blen = b ? strlen(b + 4) : 0;
    if (blen >= cap) blen = cap - 1;
    if (b) memcpy(resp, b + 4, blen);
    resp[blen] = 0;
    return 0;
}

/* maps daemon result to ack code */
static int http_to_status(int rc, int code, const char **msg)
{
    if (rc) { st.http_err++; *msg = "daemon down"; return S_DAEMON_DOWN; }
    if (code >= 200 && code < 300) { *msg = "ok"; return S_OK; }
    st.http_err++;
    *msg = (code == 409) ? "daemon conflict" : (code >= 500 ? "daemon error" : "daemon rejected");
    return S_DAEMON_ERR;
}

/* ---------------------------------------------------------------- dispatch */
static void do_get(int fd, uint8_t seq, uint8_t req, const char *path, uint8_t reply)
{
    static char resp[HTTP_RESP_MAX];
    int code = 0; const char *msg;
    int rc = http_req("GET", path, NULL, &code, resp, sizeof resp);
    int s = http_to_status(rc, code, &msg);
    if (s != S_OK) { send_ack(fd, req, seq, s, msg); return; }
    size_t l = strlen(resp);
    if (l == 0 || l > MAX_PAYLOAD) { send_ack(fd, req, seq, S_DAEMON_ERR, "bad daemon reply"); return; }
    send_frame(fd, reply, seq, resp, l);
}

static void do_write(int fd, uint8_t seq, uint8_t type, const uint8_t *pl, size_t plen)
{
    static char txt[MAX_PAYLOAD + 1], out[512], resp[HTTP_RESP_MAX];
    kv_t kv[MAX_KV]; int n = 0, code = 0; const char *msg = "bad json";
    memcpy(txt, pl, plen); txt[plen] = 0;
    if (strlen(txt) != plen || json_flat(txt, kv, &n)) { send_ack(fd, type, seq, S_BAD_PAYLOAD, "bad json"); return; }
    int s = (type == T_SET_SETTINGS) ? build_settings(kv, n, out, sizeof out, &msg)
                                     : build_command(kv, n, out, sizeof out, &msg);
    if (s != S_OK) { send_ack(fd, type, seq, s, msg); return; }
    logf_("-> %s", out);
    int rc = (type == T_SET_SETTINGS) ? http_req("PUT", "/api/settings", out, &code, resp, sizeof resp)
                                      : http_req("POST", "/api/command", out, &code, resp, sizeof resp);
    s = http_to_status(rc, code, &msg);
    send_ack(fd, type, seq, s, msg);
}

static void handle_frame(int fd, const uint8_t *body, uint16_t len)
{
    uint8_t type = body[0], seq = body[1];
    const uint8_t *pl = body + 2; size_t plen = (size_t)len - 2;
    st.rx_ok++;
    switch (type) {
    case T_PING:
        if (!bucket_take(&g_rd)) goto limited;
        send_ack(fd, type, seq, S_OK, "pong"); return;
    case T_GET_STATE:
        if (!bucket_take(&g_rd)) goto limited;
        do_get(fd, seq, type, "/api/state", T_STATE); return;
    case T_GET_SETTINGS:
        if (!bucket_take(&g_rd)) goto limited;
        do_get(fd, seq, type, "/api/settings", T_SETTINGS); return;
    case T_SET_SETTINGS:
    case T_COMMAND:
        if (!bucket_take(&g_wr)) goto limited;
        do_write(fd, seq, type, pl, plen); return;
    default:
        send_ack(fd, type, seq, S_UNKNOWN_TYPE, "unknown type"); return;
    }
limited:
    st.rate_limited++;
    send_ack(fd, type, seq, S_RATE_LIMITED, "rate limited");
}

/* --------------------------------------------------------------- serial */
static int device_ok(const char *dev, char *real, size_t cap)
{
    char rp[PATH_MAX];
    if (!realpath(dev, rp)) { fprintf(stderr, "cannot resolve %s: %s\n", dev, strerror(errno)); return 0; }
    snprintf(real, cap, "%s", rp);
    int allow_any = getenv("HMI_ALLOW_ANY") && !strcmp(getenv("HMI_ALLOW_ANY"), "1");
    if (strcmp(rp, "/dev/ttyPS1") && strcmp(rp, "/dev/ttyUL1")) {
        if (!allow_any) {
            fprintf(stderr, "refusing %s: only /dev/ttyPS1 or /dev/ttyUL1 are allowed\n", rp);
            return 0;
        }
        fprintf(stderr, "WARNING: HMI_ALLOW_ANY=1, using %s (test use only)\n", rp);
    }
    /* never touch the kernel console port */
    FILE *f = fopen("/proc/cmdline", "r");
    if (f) {
        char cl[2048] = ""; const char *base = strrchr(rp, '/') + 1;
        if (fgets(cl, sizeof cl, f)) {
            char needle[64]; snprintf(needle, sizeof needle, "console=%s", base);
            if (strstr(cl, needle)) { fprintf(stderr, "refusing %s: it is the kernel console\n", rp); fclose(f); return 0; }
        }
        fclose(f);
    }
    return 1;
}

static speed_t baud_const(int b)
{
    switch (b) {
    case 9600: return B9600; case 19200: return B19200; case 38400: return B38400;
    case 57600: return B57600; case 115200: return B115200; case 230400: return B230400;
    }
    return 0;
}

static int open_serial(const char *dev, int baud)
{
    speed_t sp = baud_const(baud);
    if (!sp) { fprintf(stderr, "unsupported baud %d\n", baud); return -1; }
    int fd = open(dev, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) { perror("open"); return -1; }
    struct termios t;
    if (tcgetattr(fd, &t)) { perror("tcgetattr"); close(fd); return -1; }
    cfmakeraw(&t);
    cfsetispeed(&t, sp); cfsetospeed(&t, sp);
    t.c_cflag |= CLOCAL | CREAD; t.c_cflag &= ~(CSTOPB | PARENB | CRTSCTS);
    t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
    if (tcsetattr(fd, TCSANOW, &t)) { perror("tcsetattr"); close(fd); return -1; }
    tcflush(fd, TCIOFLUSH);
    return fd;
}

static void on_sig(int s) { (void)s; g_stop = 1; }

int main(int argc, char **argv)
{
    const char *dev = NULL; int baud = 115200, o;
    while ((o = getopt(argc, argv, "d:b:a:p:k:vh")) != -1) {
        switch (o) {
        case 'd': dev = optarg; break;
        case 'b': baud = atoi(optarg); break;
        case 'a': g_host = optarg; break;
        case 'p': g_port = atoi(optarg); break;
        case 'k': if (read_token_file(optarg)) { fprintf(stderr, "invalid token file (must be regular, mode 0600, >=32 chars)\n"); return 2; } break;
        case 'v': g_verbose = 1; break;
        default:
            fprintf(stderr, "usage: %s -d /dev/ttyPS1|/dev/ttyUL1 -k token_file [-b baud] [-a host] [-p port] [-v]\n", argv[0]);
            return 2;
        }
    }
    if (!dev || !g_token[0]) { fprintf(stderr, "-d <device> and -k <mode-0600 token file> are required\n"); return 2; }
    char real[PATH_MAX];
    if (!device_ok(dev, real, sizeof real)) return 1;
    int fd = open_serial(real, baud);
    if (fd < 0) return 1;

    signal(SIGINT, on_sig); signal(SIGTERM, on_sig); signal(SIGPIPE, SIG_IGN);
    bucket_init(&g_rd, 20, 20);
    bucket_init(&g_wr, 5, 10);

    static parser_t p;
    p.state = P_SOF;
    logf_("listening on %s @ %d, daemon %s:%d", real, baud, g_host, g_port);

    while (!g_stop) {
        struct pollfd pf = { fd, POLLIN, 0 };
        int r = poll(&pf, 1, 100);
        if (r < 0 && errno != EINTR) break;
        if (r <= 0) continue;
        uint8_t buf[256];
        ssize_t n = read(fd, buf, sizeof buf);
        if (n <= 0) { if (n == 0) usleep(10000); continue; }
        for (ssize_t i = 0; i < n; i++) {
            double t = now_s();
            if (p.state != P_SOF && (t - p.last_byte) * 1000.0 > INTERBYTE_MS) p.state = P_SOF;
            p.last_byte = t;
            int f = parser_feed(&p, buf[i]);
            if (f == 1) handle_frame(fd, p.body, p.len);
            else if (f == -1) { st.bad_crc++; logf_("bad crc"); }
            else if (f == -2) { st.bad_len++; logf_("bad len"); }
        }
    }
    close(fd);
    fprintf(stderr, "hmi_bridge: exit rx_ok=%u bad_crc=%u bad_len=%u rate_limited=%u http_err=%u\n",
            st.rx_ok, st.bad_crc, st.bad_len, st.rate_limited, st.http_err);
    return 0;
}

/*
 * http_server.c - poultryd HTTP/1.1 API server (Task 6.2, linked to the REAL engine since Fix 4)
 *
 * Single thread, plain BSD sockets, no libraries. Called from the engine loop through http_service(), which never
 * blocks and does at most HTTP_SERVICE_BUDGET_MS of work per call.
 *
 * Engine interface: ONLY daemon/main/daemon_api.h (one header; the 6.2 mock header tests/stub/daemon_api.h is gone).
 * One server instance per process (file-scope state); http_start() returns a handle for the daemon_api.h API.
 *
 * Hard limits: header 4 KB, body 16 KB, 8 connections, 5 s per connection.
 * Connection: close is always sent. A client that stalls is dropped when its 5 s budget is used up.
 * Errors are {"ok":false,"error":"<snake_case_code>","msg":"<text>"} (shared contract A).
 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "http_util.h"
#include "daemon_api.h"
#include "engine_time.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define HDR_MAX              4096
#define BODY_MAX             16384
#define MAX_CONN             8
#define CONN_TIMEOUT_MS      5000u
#define DRAIN_TIMEOUT_MS     500u
#define HTTP_SERVICE_BUDGET_MS 30u
#define OUT_MAX              131072          /* 200 events of the longest kind still fit */
#define EVENTS_DEF           100
#define EVENTS_CAP           200
#define CMD_TABLE            64              /* remembered commands (ids) */
#define CMD_EXPIRE_MS        30000u          /* queued this long without an engine result = "expired" */

/* ---- ENGINE ADAPTER ----------------------------------------------------- */
/* The only place that knows the engine names (daemon/main/daemon_api.h).     */
#define ENG_STATUS(b, n)            daemon_status_json(g_d, (b), (n))
#define ENG_HEALTH(b, n)            daemon_health_json(g_d, (b), (n))
#define ENG_SETTINGS(b, n)          daemon_settings_json(g_d, (b), (n))
#define ENG_EVENTS(s, m, b, n)      daemon_events_json(g_d, (uint64_t)(s), (m), (b), (n))
#define ENG_PUT_SETTINGS(j, l, s, e, n) daemon_put_settings(g_d, (j), (l), (s), (e), (n))
#define ENG_SUBMIT(c, e, n)         daemon_submit_command(g_d, (c), (e), (n))
#define ENG_RESULT(t, u)            daemon_command_result(g_d, (t), (u))
/* ------------------------------------------------------------------------- */

/* Who is calling (shared contract C). hsrc_engine() gives the engine's precedence rank. */
typedef enum { HS_NONE = 0, HS_ONLINE_WEB, HS_UART_HMI, HS_ETH_CTRL, HS_LOCAL_AUTO } hsrc_t;
static const char *hsrc_name(hsrc_t s)
{
    switch (s) {
    case HS_ONLINE_WEB: return "ONLINE_WEB";
    case HS_UART_HMI:   return "UART_HMI";
    case HS_ETH_CTRL:   return "ETH_CTRL";
    case HS_LOCAL_AUTO: return "LOCAL_AUTO";
    default:            return "NONE";
    }
}
/* Contract source identity is retained through engine state and audit records.
 * UART_HMI and ETH_CTRL share the same local-operator precedence rank. */
static cmd_source_t hsrc_engine(hsrc_t s)
{
    switch (s) {
    case HS_ONLINE_WEB: return SRC_ONLINE_WEB;
    case HS_UART_HMI: return SRC_UART_HMI;
    case HS_ETH_CTRL: return SRC_ETH_CTRL;
    default: return SRC_LOCAL_AUTO;
    }
}

typedef enum { C_FREE = 0, C_READ, C_WRITE, C_DRAIN } cstate_t;

typedef struct {
    int      fd;
    cstate_t state;
    uint64_t t0;            /* accept time                                    */
    uint64_t t_drain;       /* when the response was fully sent               */
    int      loopback;      /* peer is 127.0.0.0/8                            */
    int      drain;         /* discard leftover input before closing          */
    size_t   len;           /* bytes in in[]                                  */
    size_t   scan;          /* header terminator search resume point          */
    int      hdr_done;
    size_t   hdr_len;
    size_t   body_len;
    char     method[8];
    char     path[96];
    char     query[160];
    char     token[HTTP_TOKEN_MAX + 8];
    int      have_token;
    char    *out;
    size_t   out_len, out_off;
    char     in[HDR_MAX + BODY_MAX + 1];
} conn_t;


struct http_server { int up; };
static struct http_server g_srv;
static daemon_t    *g_d;
static int          g_lfd = -1;
static http_auth_t  g_auth;                 /* all-empty until http_set_auth(): fail closed */
static int          g_tok_set[3];
static conn_t       g_conn[MAX_CONN];
static char         g_body[OUT_MAX];        /* scratch for engine JSON            */
static unsigned     g_rr;                   /* round robin start                  */
static unsigned long g_drops;

/* ---- command table: id -> tag -> state ----------------------------------- */
typedef enum { CS_QUEUED = 0, CS_APPLIED, CS_REJECTED, CS_EXPIRED } cstat_t;
typedef struct {
    int      used;
    char     id[24];
    uint32_t tag;
    cstat_t  st;
    int64_t  applied_at;
    uint64_t t0;
    hsrc_t   src;
    char     msg[96];
} crec_t;
static crec_t   g_cmds[CMD_TABLE];
static unsigned g_cmd_next;                 /* ring position for the next record  */
static uint32_t g_tag_next = 1;

/* ---- small utilities ---------------------------------------------------- */

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000);
}

static void hlog(const char *fmt, ...)
{
    va_list ap;
    fputs("poultryd: http: ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

static int set_nonblock(int fd)
{
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl < 0 || fcntl(fd, F_SETFL, fl | O_NONBLOCK) < 0)
        return -1;
    (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
    return 0;
}

static void conn_close(conn_t *c)
{
    if (c->fd >= 0)
        close(c->fd);
    free(c->out);
    memset(c, 0, sizeof *c);
    c->fd = -1;
}


/* ---- start / stop ------------------------------------------------------- */

static int set_nonblock(int fd);

http_server_t *http_start(daemon_t *d, const char *bind_addr, int port, char *err, size_t en)
{
    struct sockaddr_in sa;
    int one = 1;
    unsigned i;

    http_stop(&g_srv);
    g_d = d;
    memset(&g_auth, 0, sizeof g_auth);
    memset(g_tok_set, 0, sizeof g_tok_set);
    memset(g_cmds, 0, sizeof g_cmds);
    g_cmd_next = 0;
    for (i = 0; i < MAX_CONN; i++)
        g_conn[i].fd = -1;

    g_lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (g_lfd < 0) {
        snprintf(err, en, "http socket: %s", strerror(errno));
        return NULL;
    }
    (void)setsockopt(g_lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, bind_addr, &sa.sin_addr) != 1) {
        snprintf(err, en, "http: bad bind address '%s'", bind_addr);
        goto fail;
    }
    if (bind(g_lfd, (struct sockaddr *)&sa, sizeof sa) < 0) {
        snprintf(err, en, "http bind %s:%d: %s", bind_addr, port, strerror(errno));
        goto fail;
    }
    if (listen(g_lfd, 16) < 0 || set_nonblock(g_lfd) < 0) {
        snprintf(err, en, "http listen: %s", strerror(errno));
        goto fail;
    }
    if (strncmp(bind_addr, "127.", 4) != 0)
        hlog("WARNING: listening on %s (not loopback); tokens are the only protection and there is no TLS", bind_addr);
    hlog("listening on %s:%d", bind_addr, port);
    g_srv.up = 1;
    return &g_srv;
fail:
    close(g_lfd);
    g_lfd = -1;
    return NULL;
}

static int tok_is_set(const char *t) { return t[0] != '\0' && strcmp(t, "TODO_USER") != 0; }

int http_set_auth(http_server_t *h, const http_auth_t *a, char *err, size_t en)
{
    const char *t[3];
    int i, j;

    if (!h || !g_srv.up || !a)
        return -1;
    t[0] = a->token_cloud; t[1] = a->token_hmi; t[2] = a->token_eth;
    for (i = 0; i < 3; i++)
        for (j = i + 1; j < 3; j++)
            if (tok_is_set(t[i]) && tok_is_set(t[j]) && strcmp(t[i], t[j]) == 0) {
                snprintf(err, en, "http: two tokens are identical: every source needs its own token");
                return -1;
            }
    g_auth = *a;
    for (i = 0; i < 3; i++)
        g_tok_set[i] = tok_is_set(t[i]);
    if (!(g_tok_set[0] || g_tok_set[1] || g_tok_set[2]) && !g_auth.trust_loopback)
        hlog("WARNING: no token and trust_loopback=false: all /api calls except /api/health will answer 401");
    return 0;
}

int http_fd(const http_server_t *h) { return (h && g_srv.up) ? g_lfd : -1; }

void http_stop(http_server_t *h)
{
    unsigned i;
    (void)h;
    for (i = 0; i < MAX_CONN; i++)
        if (g_conn[i].fd >= 0 || g_conn[i].state != C_FREE)
            conn_close(&g_conn[i]);
    if (g_lfd >= 0) {
        close(g_lfd);
        g_lfd = -1;
    }
    g_srv.up = 0;
}

/* ---- response building -------------------------------------------------- */

static void queue_response(conn_t *c, int code, const char *body, size_t blen,
                           const char *extra)
{
    char hdr[384];
    int hl;
    char *o;

    hl = snprintf(hdr, sizeof hdr,
                  "HTTP/1.1 %d %s\r\n"
                  "Content-Type: application/json\r\n"
                  "Content-Length: %zu\r\n"
                  "Cache-Control: no-store\r\n"
                  "Connection: close\r\n"
                  "%s\r\n",
                  code, http_status_text(code), blen, extra ? extra : "");
    if (hl < 0 || (size_t)hl >= sizeof hdr) {
        conn_close(c);
        return;
    }
    o = malloc((size_t)hl + blen);
    if (!o) {
        conn_close(c);
        return;
    }
    memcpy(o, hdr, (size_t)hl);
    memcpy(o + hl, body, blen);
    free(c->out);
    c->out = o;
    c->out_len = (size_t)hl + blen;
    c->out_off = 0;
    c->state = C_WRITE;
}

static void respond_err_x(conn_t *c, int status, const char *code, const char *msg,
                          const char *extra_hdr, const char *extra_json)
{
    char esc[320], body[640];
    int n;

    http_json_escape(esc, sizeof esc, msg);
    n = snprintf(body, sizeof body, "{\"ok\":false,\"error\":\"%s\",\"msg\":\"%s\"%s}", code, esc,
                 extra_json ? extra_json : "");
    if (n < 0 || (size_t)n >= sizeof body)
        n = snprintf(body, sizeof body, "{\"ok\":false,\"error\":\"%s\"}", code);
    /* if the body is not fully read, leftovers must be drained before close */
    if (!c->hdr_done || c->len < c->hdr_len + c->body_len)
        c->drain = 1;
    queue_response(c, status, body, (size_t)n, extra_hdr);
}

static void respond_err(conn_t *c, int status, const char *code, const char *msg, const char *extra_hdr)
{
    respond_err_x(c, status, code, msg, extra_hdr, NULL);
}

static void respond_ok_json(conn_t *c, const char *json, size_t n)
{
    queue_response(c, 200, json, n, NULL);
}

/* ---- request parsing ---------------------------------------------------- */

static size_t find_hdr_end(conn_t *c)
{
    size_t i = c->scan;

    while (i + 4 <= c->len) {
        if (c->in[i] == '\r' && c->in[i + 1] == '\n' &&
            c->in[i + 2] == '\r' && c->in[i + 3] == '\n') {
            c->scan = i;
            return i + 4;
        }
        i++;
    }
    c->scan = (c->len >= 3) ? c->len - 3 : 0;
    return 0;
}

static int ieq(const char *a, const char *b)   /* case insensitive, ASCII */
{
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y)
            return 0;
    }
    return *a == *b;
}

/* returns 0 ok; otherwise a response has been queued */
static int parse_head(conn_t *c)
{
    char *p = c->in;
    char *line, *sp1, *sp2, *q;
    int first = 1;

    c->in[c->hdr_len - 4] = '\0';
    for (line = p; line; ) {
        char *eol = strstr(line, "\r\n");
        if (eol) { *eol = '\0'; }

        if (first) {
            first = 0;
            sp1 = strchr(line, ' ');
            if (!sp1) goto bad;
            *sp1++ = '\0';
            sp2 = strchr(sp1, ' ');
            if (!sp2) goto bad;
            *sp2++ = '\0';
            if (strncmp(sp2, "HTTP/1.", 7) != 0) goto bad;
            {
                size_t method_len = strlen(line);
                if (method_len >= sizeof c->method) goto bad;
                /* line points into c->in; copy the validated token directly.
                   Avoid snprintf's restrict contract across members of conn_t. */
                memcpy(c->method, line, method_len + 1);
            }
            q = strchr(sp1, '?');
            if (q) {
                *q++ = '\0';
                if (strlen(q) >= sizeof c->query) {
                    respond_err(c, 400, "bad_request", "query string too long", NULL);
                    return -1;
                }
                snprintf(c->query, sizeof c->query, "%s", q);
            }
            if (sp1[0] != '/' || strlen(sp1) >= sizeof c->path) goto bad;
            snprintf(c->path, sizeof c->path, "%s", sp1);
        } else if (*line) {
            char *colon = strchr(line, ':');
            char *v;
            if (!colon) goto bad;
            *colon = '\0';
            v = colon + 1;
            while (*v == ' ' || *v == '\t') v++;
            {
                size_t vl = strlen(v);
                while (vl && (v[vl - 1] == ' ' || v[vl - 1] == '\t'))
                    v[--vl] = '\0';
            }
            if (ieq(line, "content-length")) {
                char *end;
                unsigned long cl;
                if (*v < '0' || *v > '9') goto bad;
                errno = 0;
                cl = strtoul(v, &end, 10);
                if (*end != '\0' || errno == ERANGE) goto bad;
                if (cl > BODY_MAX) {
                    c->body_len = 0;
                    respond_err(c, 413, "body_too_large", "body too large (max 16384 bytes)", NULL);
                    return -1;
                }
                c->body_len = (size_t)cl;
            } else if (ieq(line, "transfer-encoding")) {
                respond_err(c, 400, "bad_request", "Transfer-Encoding not supported", NULL);
                return -1;
            } else if (ieq(line, "x-auth-token")) {
                c->have_token = 1;
                snprintf(c->token, sizeof c->token, "%s", v); /* truncation => mismatch */
            }
        }
        line = eol ? eol + 2 : NULL;
    }
    return 0;
bad:
    respond_err(c, 400, "bad_request", "malformed request", NULL);
    return -1;
}

/* ---- authentication ----------------------------------------------------- */

/* Returns 1 and sets *src when allowed, 0 when 401. See API.md "Authentication".
 * A token that is sent must match one of the configured tokens (a wrong token is ALWAYS 401, even from loopback).
 * Every configured token is compared (no early exit) so timing does not tell which one was close. */
static int authorize(const conn_t *c, hsrc_t *src)
{
    if (c->have_token) {
        static const hsrc_t map[3] = { HS_ONLINE_WEB, HS_UART_HMI, HS_ETH_CTRL };
        const char *tok[3];
        hsrc_t hit = HS_NONE;
        int i;

        tok[0] = g_auth.token_cloud; tok[1] = g_auth.token_hmi; tok[2] = g_auth.token_eth;
        for (i = 0; i < 3; i++)
            if (g_tok_set[i] && http_ct_equal(c->token, tok[i]))
                hit = map[i];
        if (hit == HS_NONE)
            return 0;
        *src = hit;
        return 1;
    }
    if (c->loopback && g_auth.trust_loopback) {
        *src = HS_LOCAL_AUTO;
        return 1;
    }
    return 0;
}

/* ---- handlers ----------------------------------------------------------- */

static void send_engine_json(conn_t *c, int n)
{
    if (n < 0 || (size_t)n >= sizeof g_body) {
        respond_err(c, 500, "engine_error", "engine error", NULL);
        return;
    }
    respond_ok_json(c, g_body, (size_t)n);
}

static int valid_id(const char *s)
{
    size_t i, n = strlen(s);

    if (n == 0 || n > 23)
        return 0;
    for (i = 0; i < n; i++) {
        char ch = s[i];
        if (!((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
              ch == '_' || ch == '-' || ch == '.'))
            return 0;
    }
    return 1;
}

static const char *cstat_name(cstat_t s)
{
    static const char *const n[] = { "queued", "applied", "rejected", "expired" };
    return n[(unsigned)s % 4];
}

static crec_t *cmd_find(const char *id)
{
    unsigned i;

    for (i = 0; i < CMD_TABLE; i++)
        if (g_cmds[i].used && strcmp(g_cmds[i].id, id) == 0)
            return &g_cmds[i];
    return NULL;
}

static crec_t *cmd_add(const char *id, uint32_t tag, hsrc_t src, cstat_t st, const char *msg)
{
    crec_t *r = &g_cmds[g_cmd_next];

    g_cmd_next = (g_cmd_next + 1) % CMD_TABLE;     /* the oldest record is overwritten */
    memset(r, 0, sizeof *r);
    r->used = 1;
    snprintf(r->id, sizeof r->id, "%s", id);
    r->tag = tag; r->src = src; r->st = st; r->t0 = now_ms();
    snprintf(r->msg, sizeof r->msg, "%s", msg ? msg : "");
    return r;
}

/* Ask the engine what became of a queued command (called when somebody polls). */
static void cmd_refresh(crec_t *r)
{
    int64_t at = 0;
    int res;

    if (r->st != CS_QUEUED)
        return;
    res = ENG_RESULT(r->tag, &at);
    if (res == DAEMON_CMD_APPLIED) {
        r->st = CS_APPLIED; r->applied_at = at;
    } else if (res == DAEMON_CMD_DROPPED) {
        r->st = CS_REJECTED;
        snprintf(r->msg, sizeof r->msg, "dropped at apply: higher source took over, or engine could not do it (see events)");
    } else if (now_ms() - r->t0 > CMD_EXPIRE_MS) {
        r->st = CS_EXPIRED;
        snprintf(r->msg, sizeof r->msg, res == DAEMON_CMD_PENDING ? "not applied within 30 s (engine tick stalled?)"
                                                                   : "the engine no longer knows this command");
    }
}

/* Parse "fan1".."fan16" -> index 0..15, or -1. */
static int fan_index(const char *ch)
{
    int n;

    if (strncmp(ch, "fan", 3) != 0 || ch[3] < '1' || ch[3] > '9')
        return -1;
    n = ch[3] - '0';
    if (ch[4] != '\0') {
        if (ch[4] < '0' || ch[4] > '9' || ch[5] != '\0')
            return -1;
        n = n * 10 + (ch[4] - '0');
    }
    return (n >= 1 && n <= 16) ? n - 1 : -1;
}

#define TR_OK    0
#define TR_BAD  (-1)       /* 400 invalid_command / unknown_command                     */
#define TR_NOTYET (-2)     /* 501 not_implemented: known canonical name, engine part comes later */
#define TR_CONFLICT (-3)   /* 409 conflict / not applicable in the selected generator mode */

/* Canonical command (shared contract C) -> engine command. code/msg are set when the result is not TR_OK. */
static int translate(const char *name, const char *channel, const char *vstr, int has_num, double vnum,
                     uint32_t duration_s, daemon_cmd_t *out, const char **code, const char **msg)
{
    int idx;

    memset(out, 0, sizeof *out);
    out->duration_s = duration_s;
    if (strcmp(name, "set_fan_mode") == 0 || strcmp(name, "set_light_mode") == 0) {
        int fan = (name[4] == 'f');                /* set_fan_mode vs set_light_mode */
        int on;

        if (fan) {
            idx = fan_index(channel);
            if (idx < 0) { *code = "invalid_command"; *msg = "channel must be fan1..fan16"; return TR_BAD; }
            out->out = OUT_FAN; out->index = (uint8_t)idx;
        } else {
            out->out = OUT_LIGHT; out->index = 0;
        }
        (void)has_num; (void)vnum;
        if (strcmp(vstr, "AUTO") == 0) {
            out->type = CMD_CLEAR_OUTPUT;
            return TR_OK;
        }
        if (strcmp(vstr, fan ? "MANUAL_ON" : "ON") == 0)       on = 1;
        else if (strcmp(vstr, fan ? "MANUAL_OFF" : "OFF") == 0) on = 0;
        else {
            *code = "invalid_command";
            *msg = fan ? "value must be AUTO, MANUAL_ON or MANUAL_OFF" : "value must be AUTO, ON or OFF";
            return TR_BAD;
        }
        out->type = CMD_SET_OUTPUT; out->on = on != 0;
        return TR_OK;
    }
    if (strcmp(name, "ack_alarm") == 0) {
        out->type = CMD_ACK_ALARMS;
        if (vstr[0] != '\0' && strcmp(vstr, "all") != 0) {      /* Fix 5g-5: one alarm, by the id of the state's alarms[] list */
            int b = alarm_bit_from_name(vstr);
            if (b < 0) { *code = "invalid_command"; *msg = "unknown alarm id (use an id from the state's alarms[] list, or \"all\")"; return TR_BAD; }
            out->alarm_mask = 1u << b;
        }
        return TR_OK;
    }
    if (strcmp(name, "mute_alarm") == 0) {            /* Fix 5g-1: value = minutes (number or numeric text), 0 or absent = until the next new alarm */
        double mn = 0;
        char *end = NULL;

        if (has_num) mn = vnum;
        else if (vstr[0] != '\0') {
            mn = strtod(vstr, &end);
            if (end == vstr || *end != '\0') mn = -1;
        }
        if (mn < 0 || mn > 1440 || mn != (double)(uint32_t)mn) {
            *code = "invalid_command"; *msg = "value (minutes) must be an integer 0..1440";
            return TR_BAD;
        }
        out->type = CMD_MUTE_ALARMS; out->mute_min = (uint32_t)mn;
        return TR_OK;
    }
    if (strcmp(name, "sync_clock") == 0) {            /* Fix 5g-2: value = UTC epoch seconds (number or numeric text) */
        double ep = -1;
        char *end = NULL;

        if (has_num) ep = vnum;
        else if (vstr[0] != '\0') {
            ep = strtod(vstr, &end);
            if (end == vstr || *end != '\0') ep = -1;
        }
        if (ep < (double)SYNC_EPOCH_MIN || ep > (double)SYNC_EPOCH_MAX || ep != (double)(int64_t)ep) {
            *code = "invalid_command"; *msg = "value must be the UTC time in epoch seconds, an integer from 1735689600 (2025-01-01) to 4102444799 (2099-12-31)";
            return TR_BAD;
        }
        out->type = CMD_SYNC_CLOCK; out->epoch = (int64_t)ep;
        return TR_OK;
    }
    if (strcmp(name, "set_feeder") == 0) {
        static const char *const feeder_names[5] = { "main_feeder", "feed_line1", "feed_line2", "feed_line3", "feed_line4" };
        int feeder = -1;
        for (int i = 0; i < 5; i++) if (strcmp(channel, feeder_names[i]) == 0) feeder = i;
        if (feeder < 0) { *code = "invalid_command"; *msg = "channel must be main_feeder or feed_line1..feed_line4"; return TR_BAD; }
        if (strcmp(vstr, "ON") != 0 && strcmp(vstr, "OFF") != 0) { *code = "invalid_command"; *msg = "value must be ON or OFF"; return TR_BAD; }
        out->type = CMD_SET_FEEDER; out->feeder_index = (uint8_t)feeder; out->on = strcmp(vstr, "ON") == 0;
        return TR_OK;
    }
    if (strcmp(name, "gen_start") == 0 || strcmp(name, "reset_power") == 0) {   /* Fix 5g-4: no value needed; duration_s = test run time of gen_start */
        out->type = strcmp(name, "gen_start") == 0 ? CMD_GEN_START : CMD_POWER_RESET;
        return TR_OK;
    }
    if (strcmp(name, "gen_stop") == 0) {
        /* MASTER FIX default: AMF owns engine start/stop; this board only senses/transfers. */
        *code = "not_applicable_amf";
        *msg = "generator engine stop is owned by the AMF controller in the default amf mode; gen_start test runs stop automatically";
        return TR_CONFLICT;
    }
    *code = "unknown_command";
    *msg = "unknown cmd; see API.md for the canonical names";
    return TR_BAD;
}

/* Common tail of POST /api/command and POST /api/ack: dedupe by id, tag, submit, record, answer. */
static void submit_cmd(conn_t *c, const char *id_in, hsrc_t src, daemon_cmd_t *cmd, const char *extra_json)
{
    char id[24], err[96] = "", resp[400], esc[200];
    crec_t *r;
    uint32_t tag;
    int rc, n;

    if (id_in[0] != '\0') {
        r = cmd_find(id_in);
        if (r) {                                   /* same id again: never run it twice */
            cmd_refresh(r);
            http_json_escape(esc, sizeof esc, r->msg);
            n = snprintf(resp, sizeof resp,
                         "{\"ok\":true,\"id\":\"%s\",\"state\":\"%s\",\"source\":\"%s\",\"duplicate\":true,\"msg\":\"%s\"}",
                         r->id, cstat_name(r->st), hsrc_name(r->src), esc);
            queue_response(c, 202, resp, (size_t)n, NULL);
            return;
        }
        snprintf(id, sizeof id, "%s", id_in);
    } else {
        snprintf(id, sizeof id, "H%u", (unsigned)g_tag_next);
    }

    tag = g_tag_next++;
    if (g_tag_next == 0)
        g_tag_next = 1;
    cmd->source = hsrc_engine(src);
    cmd->tag = tag;
    rc = ENG_SUBMIT(cmd, err, sizeof err);
    if (rc == DAEMON_OK) {
        (void)cmd_add(id, tag, src, CS_QUEUED, "");
        n = snprintf(resp, sizeof resp, "{\"ok\":true,\"id\":\"%s\",\"state\":\"queued\",\"source\":\"%s\"%s}",
                     id, hsrc_name(src), extra_json ? extra_json : "");
        queue_response(c, 202, resp, (size_t)n, NULL);
        return;
    }
    {
        char x[96];
        int status;
        const char *code;

        snprintf(x, sizeof x, ",\"id\":\"%s\",\"state\":\"rejected\"", id);
        switch (rc) {
        case DAEMON_ERR_BADARG:   status = 400; code = "invalid_command"; break;
        case DAEMON_ERR_REJECTED: status = 409; code = "rejected_precedence"; break;
        case DAEMON_ERR_FULL:     status = 503; code = "queue_full"; break;
        case DAEMON_ERR_BUSY:     status = 503; code = "busy"; break;
        default:                  status = 500; code = "engine_error"; break;
        }
        if (status == 400 || status == 409)        /* final answers are remembered so GET /api/command/<id> works */
            (void)cmd_add(id, tag, src, CS_REJECTED, err);
        respond_err_x(c, status, code, err[0] ? err : "command rejected", status == 503 ? "Retry-After: 1\r\n" : NULL,
                      status == 503 ? NULL : x);
    }
}

static void h_command(conn_t *c, const char *body, hsrc_t src)
{
    char id[32] = "", name[24] = "", channel[32] = "", reason[64] = "", vstr[24] = "";
    double num = 0, dur = 0;
    int has_num = 0, b, r;
    uint32_t duration_s = 0;
    const char *code = NULL, *msg = NULL;
    daemon_cmd_t cmd;
    int tr;

    if (!http_json_validate(body)) {
        respond_err(c, 400, "invalid_json", "invalid JSON (expected one object)", NULL);
        return;
    }
    r = http_json_get_str(body, "id", id, sizeof id);
    if (r < 0 || (r == 1 && !valid_id(id))) {
        respond_err(c, 400, "bad_field", "field id must be 1..23 chars of A-Z a-z 0-9 _ - .", NULL);
        return;
    }
    r = http_json_get_str(body, "cmd", name, sizeof name);
    if (r == 0) { respond_err(c, 400, "missing_field", "missing required field: cmd", NULL); return; }
    if (r < 0 || name[0] == '\0') {
        respond_err(c, 400, "bad_field", "field cmd must be a non-empty string (max 23 chars)", NULL);
        return;
    }
    if (http_json_get_str(body, "channel", channel, sizeof channel) < 0) {
        respond_err(c, 400, "bad_field", "field channel must be a string (max 31 chars)", NULL);
        return;
    }
    if (http_json_get_str(body, "reason", reason, sizeof reason) < 0) {
        respond_err(c, 400, "bad_field", "field reason must be a string (max 63 chars)", NULL);
        return;
    }
    r = http_json_get_str(body, "value", vstr, sizeof vstr);
    if (r < 0) {                                  /* not a (short) string: number or boolean */
        r = http_json_get_num(body, "value", &num);
        if (r == 1) {
            has_num = 1;
        } else if (r < 0 && http_json_get_bool(body, "value", &b) == 1) {
            num = b ? 1.0 : 0.0; has_num = 1;
        } else {
            respond_err(c, 400, "bad_field", "field value must be a number, a boolean or a string (max 23 chars)", NULL);
            return;
        }
    }
    r = http_json_get_num(body, "duration_s", &dur);
    if (r < 0 || (r == 1 && (dur < 0 || dur > 4294967295.0 || dur != (double)(uint32_t)dur))) {
        respond_err(c, 400, "bad_field", "field duration_s must be an integer >= 0", NULL);
        return;
    }
    if (r == 1)
        duration_s = (uint32_t)dur;
    r = http_json_get_bool(body, "hold", &b);
    if (r < 0) { respond_err(c, 400, "bad_field", "field hold must be a boolean", NULL); return; }
    if (r == 1 && b) {
        respond_err(c, 400, "hold_not_supported",
                    "the engine never holds a manual command forever: use duration_s (it is capped by manual_max_s)", NULL);
        return;
    }

    tr = translate(name, channel, vstr, has_num, num, duration_s, &cmd, &code, &msg);
    if (tr == TR_NOTYET) { respond_err(c, 501, code, msg, NULL); return; }
    if (tr == TR_CONFLICT) { respond_err(c, 409, code, msg, NULL); return; }
    if (tr != TR_OK)     { respond_err(c, 400, code, msg, NULL); return; }
    submit_cmd(c, id, src, &cmd, NULL);
}

static void h_ack(conn_t *c, const char *body, hsrc_t src)
{
    char id[32] = "", alarm[32] = "";
    double mute = 0;
    int r;
    daemon_cmd_t cmd;

    if (!http_json_validate(body)) {
        respond_err(c, 400, "invalid_json", "invalid JSON (expected one object, for example {\"alarm\":\"all\"})", NULL);
        return;
    }
    r = http_json_get_str(body, "id", id, sizeof id);
    if (r < 0 || (r == 1 && !valid_id(id))) {
        respond_err(c, 400, "bad_field", "field id must be 1..23 chars of A-Z a-z 0-9 _ - .", NULL);
        return;
    }
    if (http_json_get_str(body, "alarm", alarm, sizeof alarm) < 0) {
        respond_err(c, 400, "bad_field", "field alarm must be a string (an alarm id or \"all\")", NULL);
        return;
    }
    memset(&cmd, 0, sizeof cmd);
    if (alarm[0] != '\0' && strcmp(alarm, "all") != 0) {          /* Fix 5g-5: one alarm */
        int b = alarm_bit_from_name(alarm);
        if (b < 0) {
            respond_err(c, 400, "invalid_command", "unknown alarm id (use an id from the state's alarms[] list, or \"all\")", NULL);
            return;
        }
        cmd.alarm_mask = 1u << b;
    }
    r = http_json_get_num(body, "mute_min", &mute);
    if (r < 0 || (r == 1 && (mute < 0 || mute > 1440 || mute != (double)(uint32_t)mute))) {
        respond_err(c, 400, "bad_field", "field mute_min must be an integer 0..1440", NULL);
        return;
    }
    cmd.type = CMD_ACK_ALARMS;
    if (r == 1) { cmd.mute = true; cmd.mute_min = (uint32_t)mute; }   /* Fix 5g-1: ack + mute in the same tick */
    submit_cmd(c, id, src, &cmd, r == 1 ? ",\"mute\":\"requested\"" : NULL);
}

static void h_command_get(conn_t *c, const char *id)
{
    crec_t *r;
    char resp[360], esc[200], at[32];
    int n;

    if (!valid_id(id)) {
        respond_err(c, 400, "bad_id", "command id must be 1..23 chars of A-Z a-z 0-9 _ - .", NULL);
        return;
    }
    r = cmd_find(id);
    if (!r) {
        respond_err(c, 404, "unknown_id", "no command with this id (the daemon remembers the last 64)", NULL);
        return;
    }
    cmd_refresh(r);
    if (r->st == CS_APPLIED)
        snprintf(at, sizeof at, "%lld", (long long)r->applied_at);
    else
        snprintf(at, sizeof at, "null");
    http_json_escape(esc, sizeof esc, r->msg);
    n = snprintf(resp, sizeof resp,
                 "{\"ok\":true,\"id\":\"%s\",\"state\":\"%s\",\"applied_at\":%s,\"msg\":\"%s\",\"source\":\"%s\"}",
                 r->id, cstat_name(r->st), at, esc, hsrc_name(r->src));
    respond_ok_json(c, resp, (size_t)n);
}

/* Copy the members of "<tag>: a,b,c" (up to ';' or the end) into a JSON array body. Returns bytes written. */
static size_t list_to_json(char *out, size_t cap, const char *err, const char *tag)
{
    char key[24];
    const char *p;
    size_t o = 0;
    int first = 1;

    snprintf(key, sizeof key, "%s: ", tag);
    p = strstr(err, key);
    if (!p || cap < 4)
        return 0;
    p += strlen(key);
    while (*p && *p != ';') {
        char item[64], esc[140];
        size_t k = 0, e;

        while (*p && *p != ';' && *p != ',' && k + 1 < sizeof item)
            item[k++] = *p++;
        item[k] = '\0';
        if (*p == ',')
            p++;
        if (k == 0)
            continue;
        http_json_escape(esc, sizeof esc, item);
        e = strlen(esc);
        if (o + e + 4 >= cap)
            break;
        o += (size_t)snprintf(out + o, cap - o, "%s\"%s\"", first ? "" : ",", esc);
        first = 0;
    }
    return o;
}

static int settings_version_now(void)
{
    double v;

    if (ENG_HEALTH(g_body, sizeof g_body) < 0 || http_json_get_num(g_body, "settings_version", &v) != 1)
        return -1;
    return (int)v;
}

static void h_settings_put(conn_t *c, const char *body, hsrc_t src)
{
    char err[200] = "", cl[256], un[256], vx[40];
    int r, ver;

    if (!http_json_validate(body)) {
        respond_err(c, 400, "invalid_json", "invalid JSON (expected one object)", NULL);
        return;
    }
    r = ENG_PUT_SETTINGS(body, strlen(body), hsrc_engine(src), err, sizeof err);
    ver = settings_version_now();
    if (r == DAEMON_OK) {
        size_t a, b;
        int n;

        cl[0] = un[0] = '\0';
        a = list_to_json(cl, sizeof cl, err, "clamped");
        b = list_to_json(un, sizeof un, err, "unknown");
        (void)a; (void)b;
        n = snprintf(g_body, sizeof g_body,
                     "{\"ok\":true,\"version\":%d,\"applied_at\":%lld,\"clamped\":[%s],\"unknown\":[%s]}",
                     ver, (long long)engine_utc_now(), cl, un);
        queue_response(c, 200, g_body, (size_t)n, NULL);
        return;
    }
    snprintf(vx, sizeof vx, ",\"version\":%d", ver);
    switch (r) {
    case DAEMON_ERR_STALE:
        respond_err_x(c, 409, "stale_version", err[0] ? err : "stale base_version", NULL, ver >= 0 ? vx : NULL);
        break;
    case DAEMON_ERR_SETTINGS:
        if (strstr(err, "base_version: missing"))
            respond_err_x(c, 422, "base_version_required", err, NULL, ver >= 0 ? vx : NULL);
        else
            respond_err(c, 422, "invalid_settings", err[0] ? err : "invalid settings", NULL);
        break;
    case DAEMON_ERR_BADARG:
        respond_err(c, 400, "bad_request", err[0] ? err : "bad request", NULL);
        break;
    case DAEMON_ERR_BUSY:
        respond_err(c, 503, "busy", err[0] ? err : "busy", "Retry-After: 1\r\n");
        break;
    default:
        respond_err(c, 500, "engine_error", err[0] ? err : "engine error", NULL);
        break;
    }
}

static void h_events(conn_t *c)
{
    long since, max;
    int n;

    if (http_query_long(c->query, "since", 0, &since) < 0 || since < 0 || (unsigned long long)since > 4294967295ULL) {
        respond_err(c, 400, "bad_query", "since must be an integer >= 0", NULL);
        return;
    }
    if (http_query_long(c->query, "max", EVENTS_DEF, &max) < 0 || max < 1) {
        respond_err(c, 400, "bad_query", "max must be an integer >= 1", NULL);
        return;
    }
    if (max > EVENTS_CAP)
        max = EVENTS_CAP;
    n = ENG_EVENTS(since, (int)max, g_body, sizeof g_body);
    send_engine_json(c, n);
}

static void dispatch(conn_t *c)
{
    const char *body = c->in + c->hdr_len;
    const char *allow;
    hsrc_t src = HS_NONE;
    int is_get, is_put, is_post;
    int is_cmd_id = strncmp(c->path, "/api/command/", 13) == 0;

    c->in[c->hdr_len + c->body_len] = '\0';
    is_get  = strcmp(c->method, "GET") == 0;
    is_put  = strcmp(c->method, "PUT") == 0;
    is_post = strcmp(c->method, "POST") == 0;

    if (strcmp(c->path, "/api/health") == 0) {
        if (!is_get) { respond_err(c, 405, "method_not_allowed", "method not allowed", "Allow: GET\r\n"); return; }
        send_engine_json(c, ENG_HEALTH(g_body, sizeof g_body));
        return;
    }

    if (strcmp(c->path, "/api/status") == 0 || strcmp(c->path, "/api/state") == 0 ||
        strcmp(c->path, "/api/events") == 0 || is_cmd_id)
        allow = "Allow: GET\r\n";
    else if (strcmp(c->path, "/api/settings") == 0)
        allow = "Allow: GET, PUT\r\n";
    else if (strcmp(c->path, "/api/command") == 0 || strcmp(c->path, "/api/ack") == 0)
        allow = "Allow: POST\r\n";
    else {
        respond_err(c, 404, "not_found", "not found", NULL);
        return;
    }

    if (!authorize(c, &src)) {
        respond_err(c, 401, "unauthorized", "unauthorized", NULL);
        return;
    }

    if (strcmp(c->path, "/api/status") == 0 || strcmp(c->path, "/api/state") == 0) {
        if (!is_get) goto m405;
        send_engine_json(c, ENG_STATUS(g_body, sizeof g_body));
    } else if (strcmp(c->path, "/api/events") == 0) {
        if (!is_get) goto m405;
        h_events(c);
    } else if (is_cmd_id) {
        if (!is_get) goto m405;
        h_command_get(c, c->path + 13);
    } else if (strcmp(c->path, "/api/settings") == 0) {
        if (is_get)
            send_engine_json(c, ENG_SETTINGS(g_body, sizeof g_body));
        else if (is_put)
            h_settings_put(c, body, src);
        else
            goto m405;
    } else if (strcmp(c->path, "/api/ack") == 0) {
        if (!is_post) goto m405;
        h_ack(c, body, src);
    } else {
        if (!is_post) goto m405;
        h_command(c, body, src);
    }
    return;
m405:
    respond_err(c, 405, "method_not_allowed", "method not allowed", allow);
}

/* ---- connection state machine ------------------------------------------- */

static void conn_read(conn_t *c)
{
    int loops;

    for (loops = 0; loops < 8; loops++) {
        size_t room = HDR_MAX + BODY_MAX - c->len;
        ssize_t r;

        if (room == 0)
            break;
        r = recv(c->fd, c->in + c->len, room, MSG_DONTWAIT);
        if (r > 0) {
            c->len += (size_t)r;
        } else if (r == 0) {
            conn_close(c);              /* peer gave up before a full request */
            return;
        } else if (errno == EINTR) {
            continue;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            break;
        } else {
            conn_close(c);
            return;
        }

        if (!c->hdr_done) {
            size_t end = find_hdr_end(c);
            if (!end) {
                if (c->len >= HDR_MAX) {
                    respond_err(c, 431, "header_too_large", "request header too large (max 4096 bytes)", NULL);
                    return;
                }
                continue;
            }
            if (end > HDR_MAX) {
                respond_err(c, 431, "header_too_large", "request header too large (max 4096 bytes)", NULL);
                return;
            }
            c->hdr_len = end;
            if (parse_head(c) != 0)
                return;
            c->hdr_done = 1;
        }
        if (c->hdr_done && c->len >= c->hdr_len + c->body_len) {
            dispatch(c);
            return;
        }
    }
}

static void conn_write(conn_t *c)
{
    while (c->out_off < c->out_len) {
        ssize_t w = send(c->fd, c->out + c->out_off, c->out_len - c->out_off,
                         MSG_DONTWAIT | MSG_NOSIGNAL);
        if (w > 0) {
            c->out_off += (size_t)w;
        } else if (w < 0 && errno == EINTR) {
            continue;
        } else if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return;                     /* retry next tick; 5 s budget applies */
        } else {
            conn_close(c);
            return;
        }
    }
    if (c->drain) {
        shutdown(c->fd, SHUT_WR);
        c->state = C_DRAIN;
        c->t_drain = now_ms();
    } else {
        conn_close(c);
    }
}

static void conn_drain(conn_t *c)
{
    char sink[512];
    int i;

    for (i = 0; i < 8; i++) {
        ssize_t r = recv(c->fd, sink, sizeof sink, MSG_DONTWAIT);
        if (r == 0) { conn_close(c); return; }
        if (r < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            conn_close(c);
            return;
        }
    }
    if (now_ms() - c->t_drain > DRAIN_TIMEOUT_MS)
        conn_close(c);
}

static void conn_service(conn_t *c, uint64_t now)
{
    if (c->state != C_DRAIN && now - c->t0 > CONN_TIMEOUT_MS) {
        g_drops++;
        if (g_drops <= 20 || g_drops % 100 == 0)
            hlog("dropped stalled connection (%lu so far)", g_drops);
        conn_close(c);
        return;
    }
    if (c->state == C_READ)
        conn_read(c);
    if (c->fd >= 0 && c->state == C_WRITE)
        conn_write(c);
    if (c->fd >= 0 && c->state == C_DRAIN)
        conn_drain(c);
}

static void accept_new(uint64_t start)
{
    int guard;

    for (guard = 0; guard < 16; guard++) {
        struct sockaddr_in pa;
        socklen_t pl = sizeof pa;
        int fd;
        unsigned i;

        if (now_ms() - start >= HTTP_SERVICE_BUDGET_MS)
            return;
        fd = accept(g_lfd, (struct sockaddr *)&pa, &pl);
        if (fd < 0)
            return;                     /* EAGAIN, or a transient error */
        if (set_nonblock(fd) < 0) {
            close(fd);
            continue;
        }
        for (i = 0; i < MAX_CONN; i++)
            if (g_conn[i].state == C_FREE)
                break;
        if (i == MAX_CONN) {
            static const char body[] = "{\"ok\":false,\"error\":\"too_many_clients\",\"msg\":\"all connection slots are busy\"}";
            char busy[256];
            int bl = snprintf(busy, sizeof busy,
                "HTTP/1.1 503 Service Unavailable\r\n"
                "Content-Type: application/json\r\n"
                "Content-Length: %zu\r\n"
                "Retry-After: 1\r\n"
                "Connection: close\r\n\r\n%s", sizeof body - 1, body);
            (void)send(fd, busy, (size_t)bl, MSG_DONTWAIT | MSG_NOSIGNAL);
            close(fd);
            continue;
        }
        memset(&g_conn[i], 0, sizeof g_conn[i]);
        g_conn[i].fd = fd;
        g_conn[i].state = C_READ;
        g_conn[i].t0 = now_ms();
        g_conn[i].loopback = (ntohl(pa.sin_addr.s_addr) >> 24) == 127u;
    }
}

void http_service(http_server_t *h)
{
    uint64_t start;
    unsigned k;

    if (!h || !g_srv.up || g_lfd < 0)
        return;
    start = now_ms();
    accept_new(start);
    for (k = 0; k < MAX_CONN; k++) {
        conn_t *c = &g_conn[(k + g_rr) % MAX_CONN];
        if (c->state != C_FREE)
            conn_service(c, now_ms());
        if (now_ms() - start >= HTTP_SERVICE_BUDGET_MS)
            break;
    }
    g_rr++;
}

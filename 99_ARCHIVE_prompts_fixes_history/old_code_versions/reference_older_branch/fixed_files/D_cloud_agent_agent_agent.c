/*
 * agent.c -- board-side cloud agent (relay only; it NEVER decides control).
 *
 *   daemon  --GET /api/events?since=N-->  agent  --HTTPS POST (wget|curl)-->  Google Apps Script
 *   daemon  <--POST /api/command|settings--  agent  <-- {commands, settings, acked_id} --
 *
 * - Polls the daemon's /api/events (loopback only), uploads with the ORIGINAL timestamps.
 * - One Google round trip per cycle ("sync"): events + health + 'applied at' reports go up,
 *   acked_id + pending commands/settings come back (each Google request takes ~3 s, so we batch).
 * - Store-and-forward: the cursor only advances after Google acknowledged the batch; the
 *   daemon keeps the events, so an offline period just means a bigger next batch.
 * - Commands are forwarded AT MOST ONCE: the id is written to the state file (fsync) before it is
 *   forwarded; after a crash it is reported as "unknown", never replayed.
 * - Secret key: /etc/poultry/agent.conf (must be 0600 root). It travels only inside the HTTPS body
 *   (a 0600 temp file), never on a command line, never in logs.
 *
 * Plain C11 + POSIX, no libraries. TLS is delegated to the system "wget" (BusyBox ok) or "curl".
 *
 * Daemon API used (shared contract C, `daemon/http/API.md`), header `X-Auth-Token: <token_cloud>`:
 *   GET  /api/events?since=<seq>&max=<n>  ->
 *        {"ok":true,"epoch":<n>,"oldest_seq":N,"last_seq":N,
 *         "events":[{"seq":N,"ts":<unix s>,"kind":"alarm|power|feed|config|command|boot|health", ...},...]}
 *        (the agent uploads each event with "seq" renamed to "id": that is the name code.gs uses)
 *   POST /api/command   body = flat command object -> 202 {"ok":true,"id":..,"state":"queued"}, then GET /api/command/<id>
 *   GET  /api/settings                             -> the settings document, incl. "version"
 *   PUT  /api/settings  {"base_version":<version>,"<key>":<value>}  (merge; 200 | 409 stale | 422 invalid)
 *   GET  /api/state                                -> contract D state (<= 20 KB); the agent fills net{} + board.agent + board.device_id
 *        (Fix 6e1: `agent -S` prints it; Fix 6e2: it goes up in every sync)
 */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define AGENT_VERSION "8.0.0"
#define RING_N        48
#define MAX_BODY      (96u * 1024u)
#define MAX_DAEMON_RESP (512u * 1024u)
#define MAX_CLOUD_RESP  (64u * 1024u)
#define MAX_CMDS_PER_SYNC 10
#define MAX_STATE     (20u * 1024u)        /* contract: the state the agent forwards is at most 20 KB */

/* ------------------------------------------------------------------ config */
typedef struct {
    char cloud_url[1024];
    char device_key[256];
    char device_id[48];
    char daemon_host[64];
    int  daemon_port;
    char daemon_token[128];
    char state_file[256];
    char tmp_dir[128];
    char client[16];            /* wget | curl */
    int  sync_interval;         /* s */
    int  batch_max;             /* events per daemon poll */
    int  http_timeout;          /* s, per Google request */
    int  tel_period;            /* s, 1 telemetry sample per period */
    int  max_backoff;           /* s */
    int  state_save_s;          /* cursor persisted at most this often (flash wear) */
    /* Fix 6e1: where net{} is read from. Defaults are the real Linux paths; the keys exist so a test can point them at fixtures. */
    char net_iface[20];         /* the interface the daemon talks to the world on (default eth0) */
    char net_sys[128];          /* /sys/class/net */
    char net_route[128];        /* /proc/net/route */
    char net_ifaces[128];       /* /etc/network/interfaces */
    char net_proc[128];         /* /proc */
    char inet_probe[40];        /* "a.b.c.d:port" TCP-connect target for net.internet; empty = net.internet stays null */
    int  net_check_s;           /* dhcp scan + internet probe at most this often */
} conf_t;

static int g_verbose;
static volatile sig_atomic_t g_stop;

static void logf_(const char *lvl, const char *fmt, ...)
{
    char ts[32]; time_t t = time(NULL); struct tm tmv;
    gmtime_r(&t, &tmv);
    strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ", &tmv);
    fprintf(stderr, "%s %s agent: ", ts, lvl);
    va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fputc('\n', stderr);
}
#define LOGI(...) logf_("INFO", __VA_ARGS__)
#define LOGW(...) logf_("WARN", __VA_ARGS__)
#define LOGE(...) logf_("ERR ", __VA_ARGS__)
#define LOGV(...) do { if (g_verbose) logf_("DBG ", __VA_ARGS__); } while (0)

static void scopy(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
    return s;
}

static int conf_load(conf_t *c, const char *path)
{
    memset(c, 0, sizeof *c);
    scopy(c->daemon_host, sizeof c->daemon_host, "127.0.0.1");
    c->daemon_port = 8080;
    scopy(c->state_file, sizeof c->state_file, "/var/lib/poultry/agent.state");
    scopy(c->tmp_dir, sizeof c->tmp_dir, "/tmp");
    scopy(c->client, sizeof c->client, "wget");
    scopy(c->device_id, sizeof c->device_id, "board1");
    c->sync_interval = 60; c->batch_max = 100; c->http_timeout = 25;
    c->tel_period = 60; c->max_backoff = 600; c->state_save_s = 300;
    scopy(c->net_iface, sizeof c->net_iface, "eth0"); scopy(c->net_sys, sizeof c->net_sys, "/sys/class/net");
    scopy(c->net_route, sizeof c->net_route, "/proc/net/route"); scopy(c->net_ifaces, sizeof c->net_ifaces, "/etc/network/interfaces");
    scopy(c->net_proc, sizeof c->net_proc, "/proc"); c->net_check_s = 60;

    struct stat st;
    if (stat(path, &st) != 0) { LOGE("cannot open %s: %s", path, strerror(errno)); return -1; }
    if (st.st_mode & 077) {
        LOGE("%s is readable by group/others (mode %o); it holds the secret key. chmod 600 it.", path, st.st_mode & 0777);
        return -1;
    }
    FILE *f = fopen(path, "r");
    if (!f) { LOGE("cannot open %s: %s", path, strerror(errno)); return -1; }
    char line[1400];
    while (fgets(line, sizeof line, f)) {
        char *s = trim(line);
        if (!*s || *s == '#') continue;
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = trim(s), *v = trim(eq + 1);
        if (!strcmp(k, "cloud_url")) scopy(c->cloud_url, sizeof c->cloud_url, v);
        else if (!strcmp(k, "device_key")) scopy(c->device_key, sizeof c->device_key, v);
        else if (!strcmp(k, "device_id")) scopy(c->device_id, sizeof c->device_id, v);
        else if (!strcmp(k, "daemon_host")) scopy(c->daemon_host, sizeof c->daemon_host, v);
        else if (!strcmp(k, "daemon_port")) c->daemon_port = atoi(v);
        else if (!strcmp(k, "daemon_token")) scopy(c->daemon_token, sizeof c->daemon_token, v);
        else if (!strcmp(k, "state_file")) scopy(c->state_file, sizeof c->state_file, v);
        else if (!strcmp(k, "tmp_dir")) scopy(c->tmp_dir, sizeof c->tmp_dir, v);
        else if (!strcmp(k, "https_client")) scopy(c->client, sizeof c->client, v);
        else if (!strcmp(k, "sync_interval_s")) c->sync_interval = atoi(v);
        else if (!strcmp(k, "batch_max")) c->batch_max = atoi(v);
        else if (!strcmp(k, "http_timeout_s")) c->http_timeout = atoi(v);
        else if (!strcmp(k, "telemetry_period_s")) c->tel_period = atoi(v);
        else if (!strcmp(k, "max_backoff_s")) c->max_backoff = atoi(v);
        else if (!strcmp(k, "state_save_s")) c->state_save_s = atoi(v);
        else if (!strcmp(k, "net_iface")) scopy(c->net_iface, sizeof c->net_iface, v);
        else if (!strcmp(k, "net_sys_dir")) scopy(c->net_sys, sizeof c->net_sys, v);
        else if (!strcmp(k, "net_route_file")) scopy(c->net_route, sizeof c->net_route, v);
        else if (!strcmp(k, "net_interfaces_file")) scopy(c->net_ifaces, sizeof c->net_ifaces, v);
        else if (!strcmp(k, "net_proc_dir")) scopy(c->net_proc, sizeof c->net_proc, v);
        else if (!strcmp(k, "internet_probe")) scopy(c->inet_probe, sizeof c->inet_probe, v);
        else if (!strcmp(k, "net_check_s")) c->net_check_s = atoi(v);
        else LOGW("unknown config key '%s' ignored", k);
    }
    fclose(f);
    if (strncmp(c->cloud_url, "https://", 8) && strncmp(c->cloud_url, "http://127.0.0.1", 16)) {
        LOGE("cloud_url must be https:// (http:// only to 127.0.0.1 for tests)"); return -1;
    }
    if (strlen(c->device_key) < 20) { LOGE("device_key missing/too short"); return -1; }
    if (strlen(c->cloud_url) > 1500 || strchr(c->cloud_url, '\'') || strchr(c->cloud_url, ' ')) { LOGE("bad cloud_url"); return -1; }
    if (strcmp(c->client, "wget") && strcmp(c->client, "curl")) { LOGE("https_client must be wget or curl"); return -1; }
    if (c->sync_interval < 10) c->sync_interval = 10;
    if (c->batch_max < 1) c->batch_max = 1;
    if (c->batch_max > 200) c->batch_max = 200;      /* daemon caps /api/events at 200 */
    if (c->http_timeout < 5) c->http_timeout = 5;
    if (c->tel_period < 1) c->tel_period = 1;
    if (c->net_check_s < 10) c->net_check_s = 10;
    {   /* the interface name goes into a file path: letters, digits, _ . - only */
        size_t n = strlen(c->net_iface); int bad = (n == 0 || n > 15);
        for (size_t i = 0; i < n && !bad; i++) { char ch = c->net_iface[i]; if (!(isalnum((unsigned char)ch) || ch == '_' || ch == '.' || ch == '-')) bad = 1; }
        if (bad || !strcmp(c->net_iface, ".") || !strcmp(c->net_iface, "..")) { LOGE("bad net_iface"); return -1; }
    }
    if (c->daemon_port < 1 || c->daemon_port > 65535) { LOGE("bad daemon_port"); return -1; }
    return 0;
}

/* ------------------------------------------------------------ byte buffer */
typedef struct { char *p; size_t n, max; int over; } buf_t;

static void b_init(buf_t *b, size_t max)
{
    b->p = (char *)malloc(max); b->n = 0; b->max = max; b->over = (b->p == NULL);
    if (b->p) b->p[0] = 0;
}
static void b_reset(buf_t *b) { b->n = 0; b->over = (b->p == NULL); if (b->p) b->p[0] = 0; }
static int b_addn(buf_t *b, const char *s, size_t n)
{
    if (b->over) return -1;
    if (b->n + n + 1 > b->max) { b->over = 1; return -1; }
    memcpy(b->p + b->n, s, n); b->n += n; b->p[b->n] = 0;
    return 0;
}
static int b_add(buf_t *b, const char *s) { return b_addn(b, s, strlen(s)); }
static int b_printf(buf_t *b, const char *fmt, ...)
{
    char tmp[320];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= sizeof tmp) { b->over = 1; return -1; }
    return b_addn(b, tmp, (size_t)n);
}
static int b_jstr(buf_t *b, const char *s)      /* JSON string with escaping */
{
    b_add(b, "\"");
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') { char t[3] = { '\\', (char)ch, 0 }; b_add(b, t); }
        else if (ch < 0x20 || ch == 0x7f) b_printf(b, "\\u%04x", ch);
        else { char t[2] = { (char)ch, 0 }; b_add(b, t); }
    }
    return b_add(b, "\"");
}

/* ------------------------------------------------- tiny JSON scanner (read-only, no allocation) */
static const char *js_ws(const char *p, const char *e) { while (p < e && isspace((unsigned char)*p)) p++; return p; }

static const char *js_skip_str(const char *p, const char *e)   /* p at opening quote */
{
    if (p >= e || *p != '"') return NULL;
    for (p++; p < e; p++) {
        if (*p == '\\') { p++; continue; }
        if (*p == '"') return p + 1;
    }
    return NULL;
}
static const char *js_skip_val(const char *p, const char *e)
{
    p = js_ws(p, e);
    if (p >= e) return NULL;
    if (*p == '"') return js_skip_str(p, e);
    if (*p == '{' || *p == '[') {
        int depth = 0;
        for (; p < e; p++) {
            if (*p == '"') { p = js_skip_str(p, e); if (!p) return NULL; p--; continue; }
            if (*p == '{' || *p == '[') depth++;
            else if (*p == '}' || *p == ']') { if (--depth == 0) return p + 1; }
        }
        return NULL;
    }
    while (p < e && *p != ',' && *p != '}' && *p != ']' && !isspace((unsigned char)*p)) p++;
    return p;
}
/* obj: range of a JSON object. Finds top-level member 'key'; value range -> *vs,*ve */
static int js_member(const char *obj, const char *end, const char *key, const char **vs, const char **ve)
{
    const char *p = js_ws(obj, end);
    if (p >= end || *p != '{') return 0;
    p++;
    size_t kl = strlen(key);
    for (;;) {
        p = js_ws(p, end);
        if (p >= end || *p == '}') return 0;
        if (*p == ',') { p++; continue; }
        const char *ke = js_skip_str(p, end);
        if (!ke) return 0;
        int match = ((size_t)(ke - p) == kl + 2 && !memcmp(p + 1, key, kl));
        p = js_ws(ke, end);
        if (p >= end || *p != ':') return 0;
        p = js_ws(p + 1, end);
        const char *v = p, *vend = js_skip_val(p, end);
        if (!vend) return 0;
        if (match) { *vs = v; *ve = vend; return 1; }
        p = vend;
    }
}
static int js_ll(const char *vs, const char *ve, long long *out)
{
    char t[40]; size_t n = (size_t)(ve - vs);
    if (n == 0 || n >= sizeof t || *vs == '"') return 0;
    memcpy(t, vs, n); t[n] = 0;
    char *endp; errno = 0;
    double d = strtod(t, &endp);
    if (endp == t || errno) return 0;
    *out = (long long)d;
    return 1;
}
static int js_true(const char *vs, const char *ve) { return (ve - vs) == 4 && !memcmp(vs, "true", 4); }
static int js_str(const char *vs, const char *ve, char *out, size_t cap)
{
    if (vs >= ve || *vs != '"' || ve[-1] != '"' || cap == 0) return 0;
    size_t o = 0;
    for (const char *p = vs + 1; p < ve - 1; p++) {
        char ch = *p;
        if (ch == '\\' && p + 1 < ve - 1) {
            p++;
            switch (*p) {
            case 'n': case 't': case 'r': ch = ' '; break;
            case 'u': ch = '?'; if (p + 4 < ve) p += 4; break;
            default: ch = *p;
            }
        }
        if (o + 1 < cap) out[o++] = ch;
    }
    out[o] = 0;
    return 1;
}
/* iterate array elements. *it must be NULL on first call. */
static int js_arr_next(const char *vs, const char *ve, const char **it, const char **es, const char **ee)
{
    const char *p = *it ? *it : vs + 1;
    if (vs >= ve || *vs != '[') return 0;
    for (;;) {
        p = js_ws(p, ve);
        if (p >= ve || *p == ']') return 0;
        if (*p == ',') { p++; continue; }
        const char *q = js_skip_val(p, ve);
        if (!q) return 0;
        *es = p; *ee = q; *it = q;
        return 1;
    }
}

/* ------------------------------------------------------------------ state */
typedef struct {
    char id[16];
    int  used;
    int  done;        /* 0 = forwarding (crash in between => "unknown"), 1 = result known */
    int  ok;          /* 1 applied, 0 rejected, 2 unknown */
    long long applied_at;
    int  reported;    /* the cloud acknowledged our report */
    char msg[96];
} ring_t;

typedef struct {
    long long cursor;
    char epoch[48];
    long long tel_bucket;
    long long lost;
    long long start_ts;
    ring_t ring[RING_N];
    int ring_next;
    int dirty;
    time_t last_save;
} state_t;

static void sanitize_msg(char *s)
{
    for (; *s; s++) if (*s == '|' || *s == '\n' || *s == '\r' || (unsigned char)*s < 0x20) *s = ' ';
}

static int state_save(const conf_t *c, state_t *s)
{
    char tmp[300];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", c->state_file) >= (int)sizeof tmp) return -1;
    FILE *f = fopen(tmp, "w");
    if (!f) { LOGE("state: cannot write %s: %s", tmp, strerror(errno)); return -1; }
    fprintf(f, "cursor=%lld\nepoch=%s\ntel=%lld\nlost=%lld\n", s->cursor, s->epoch, s->tel_bucket, s->lost);
    for (int i = 0; i < RING_N; i++) {
        const ring_t *r = &s->ring[i];
        if (!r->used) continue;
        char m[96]; scopy(m, sizeof m, r->msg); sanitize_msg(m);
        fprintf(f, "r=%s|%d|%d|%lld|%d|%s\n", r->id, r->done, r->ok, r->applied_at, r->reported, m);
    }
    fflush(f);
    fsync(fileno(f));
    if (fclose(f) != 0) { LOGE("state: write failed"); return -1; }
    if (rename(tmp, c->state_file) != 0) { LOGE("state: rename failed: %s", strerror(errno)); return -1; }
    s->dirty = 0; s->last_save = time(NULL);
    return 0;
}

static void state_load(const conf_t *c, state_t *s)
{
    memset(s, 0, sizeof *s);
    s->start_ts = (long long)time(NULL);
    FILE *f = fopen(c->state_file, "r");
    if (!f) { LOGI("no state file yet (%s): starting from event 0", c->state_file); return; }
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char *nl = strchr(line, '\n'); if (nl) *nl = 0;
        if (!strncmp(line, "cursor=", 7)) s->cursor = atoll(line + 7);
        else if (!strncmp(line, "epoch=", 6)) scopy(s->epoch, sizeof s->epoch, line + 6);
        else if (!strncmp(line, "tel=", 4)) s->tel_bucket = atoll(line + 4);
        else if (!strncmp(line, "lost=", 5)) s->lost = atoll(line + 5);
        else if (!strncmp(line, "r=", 2) && s->ring_next < RING_N) {
            ring_t *r = &s->ring[s->ring_next];
            char *p = line + 2, *f1 = strtok(p, "|"), *f2 = strtok(NULL, "|"), *f3 = strtok(NULL, "|"),
                 *f4 = strtok(NULL, "|"), *f5 = strtok(NULL, "|"), *f6 = strtok(NULL, "");
            if (!f1 || !f2 || !f3 || !f4 || !f5) continue;
            memset(r, 0, sizeof *r);
            scopy(r->id, sizeof r->id, f1);
            r->used = 1; r->done = atoi(f2); r->ok = atoi(f3); r->applied_at = atoll(f4); r->reported = atoi(f5);
            scopy(r->msg, sizeof r->msg, f6 ? f6 : "");
            if (!r->done) {            /* we died between "mark" and "result": never replay */
                r->done = 1; r->ok = 2; r->reported = 0;
                scopy(r->msg, sizeof r->msg, "agent restarted while forwarding; outcome unknown");
                s->dirty = 1;
            }
            s->ring_next++;
        }
    }
    fclose(f);
    s->ring_next %= RING_N;
    LOGI("state loaded: cursor=%lld epoch=%s", s->cursor, s->epoch[0] ? s->epoch : "-");
}

static ring_t *ring_find(state_t *s, const char *id)
{
    for (int i = 0; i < RING_N; i++) if (s->ring[i].used && !strcmp(s->ring[i].id, id)) return &s->ring[i];
    return NULL;
}
static ring_t *ring_add(state_t *s, const char *id)
{
    /* overwrite the oldest slot, but prefer one that has already been reported */
    int idx = -1;
    for (int k = 0; k < RING_N; k++) {
        int i = (s->ring_next + k) % RING_N;
        if (!s->ring[i].used || s->ring[i].reported) { idx = i; break; }
    }
    if (idx < 0) idx = s->ring_next;
    ring_t *r = &s->ring[idx];
    memset(r, 0, sizeof *r);
    scopy(r->id, sizeof r->id, id);
    r->used = 1;
    s->ring_next = (idx + 1) % RING_N;
    return r;
}

/* ---------------------------------------------------- loopback HTTP client (daemon) */
static int daemon_http(const conf_t *c, const char *method, const char *path, const char *body, size_t blen,
                       char *resp, size_t cap, size_t *rlen, int *status)
{
    *status = 0; *rlen = 0;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct timeval tv = { 5, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons((uint16_t)c->daemon_port);
    if (inet_pton(AF_INET, c->daemon_host, &a.sin_addr) != 1) { close(fd); return -1; }
    if (connect(fd, (struct sockaddr *)&a, sizeof a) != 0) { close(fd); return -1; }

    char hdr[512];
    int n = snprintf(hdr, sizeof hdr, "%s %s HTTP/1.0\r\nHost: %s\r\nConnection: close\r\nAccept: application/json\r\n", method, path, c->daemon_host);
    if (c->daemon_token[0]) n += snprintf(hdr + n, sizeof hdr - (size_t)n, "X-Auth-Token: %s\r\n", c->daemon_token);
    if (body) n += snprintf(hdr + n, sizeof hdr - (size_t)n, "Content-Type: application/json\r\nContent-Length: %zu\r\n", blen);
    n += snprintf(hdr + n, sizeof hdr - (size_t)n, "\r\n");
    if (n <= 0 || (size_t)n >= sizeof hdr) { close(fd); return -1; }
    if (send(fd, hdr, (size_t)n, MSG_NOSIGNAL) != n) { close(fd); return -1; }
    if (body && blen) {
        size_t off = 0;
        while (off < blen) {
            ssize_t w = send(fd, body + off, blen - off, MSG_NOSIGNAL);
            if (w <= 0) { close(fd); return -1; }
            off += (size_t)w;
        }
    }
    size_t got = 0;
    for (;;) {
        if (got + 1 >= cap) { close(fd); return -2; }              /* response too large */
        ssize_t r = recv(fd, resp + got, cap - 1 - got, 0);
        if (r < 0) { if (errno == EINTR) continue; close(fd); return -1; }
        if (r == 0) break;
        got += (size_t)r;
    }
    close(fd);
    resp[got] = 0;
    if (got < 12 || strncmp(resp, "HTTP/", 5)) return -1;
    *status = atoi(resp + 9);
    char *sep = strstr(resp, "\r\n\r\n");
    if (!sep) return -1;
    *sep = 0;
    if (strcasestr(resp, "transfer-encoding: chunked")) return -3;   /* not supported: ask daemon for HTTP/1.0 style */
    size_t hl = (size_t)(sep - resp) + 4;
    memmove(resp, resp + hl, got - hl + 1);
    *rlen = got - hl;
    return 0;
}

/* ---------------------------------------------- HTTPS to Google via wget / curl */
static int read_file(const char *path, char *dst, size_t cap, size_t *len)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    size_t n = fread(dst, 1, cap - 1, f);
    fclose(f);
    dst[n] = 0; *len = n;
    return 0;
}

static int run_cmd(char *const argv[], const char *errfile, int timeout_s)
{
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) { dup2(dn, 0); dup2(dn, 1); }
        int ef = open(errfile, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (ef >= 0) dup2(ef, 2);
        execvp(argv[0], argv);
        _exit(127);
    }
    int st = 0;
    for (int waited = 0; ; waited += 100) {
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid) break;
        if (r < 0 && errno != EINTR) return -1;
        if (waited >= (timeout_s + 5) * 1000) { kill(pid, SIGKILL); waitpid(pid, &st, 0); return -1; }
        struct timespec ts = { 0, 100 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
    return (WIFEXITED(st) && WEXITSTATUS(st) == 0) ? 0 : -1;
}

static int looks_like_reply(const char *s) { return strchr(s, '{') && strstr(s, "\"ok\""); }

/* POST body to cloud_url; reply text -> resp. 0 on success. */
static int https_post(const conf_t *c, const char *body, size_t blen, char *resp, size_t cap)
{
    char reqf[200], outf[200], errf[200], tos[16];
    snprintf(reqf, sizeof reqf, "%s/poultry-agent.req", c->tmp_dir);
    snprintf(outf, sizeof outf, "%s/poultry-agent.out", c->tmp_dir);
    snprintf(errf, sizeof errf, "%s/poultry-agent.err", c->tmp_dir);
    snprintf(tos, sizeof tos, "%d", c->http_timeout);
    mkdir(c->tmp_dir, 0700);

    unlink(reqf);                                                    /* body holds the key: 0600, fresh inode */
    int fd = open(reqf, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0) { LOGE("cannot create %s: %s", reqf, strerror(errno)); return -1; }
    size_t off = 0;
    while (off < blen) { ssize_t w = write(fd, body + off, blen - off); if (w <= 0) { close(fd); unlink(reqf); return -1; } off += (size_t)w; }
    close(fd);
    unlink(outf);

    int rc;
    if (!strcmp(c->client, "curl")) {
        char *argv[] = { "curl", "-sS", "-L", "--max-time", tos, "-H", "Content-Type: application/json",
                         "--data-binary", NULL, "-o", outf, (char *)c->cloud_url, NULL };
        char at[220]; snprintf(at, sizeof at, "@%s", reqf);
        argv[8] = at;
        rc = run_cmd(argv, errf, c->http_timeout);
    } else {
        char pf[220]; snprintf(pf, sizeof pf, "--post-file=%s", reqf);
        char *argv[] = { "wget", "-q", "-S", "-O", outf, "-T", tos, "--header", "Content-Type: application/json",
                         pf, (char *)c->cloud_url, NULL };
        rc = run_cmd(argv, errf, c->http_timeout);
    }
    unlink(reqf);                                                    /* key no longer on disk */

    size_t n = 0;
    resp[0] = 0;
    if (read_file(outf, resp, cap, &n) == 0 && looks_like_reply(resp)) { unlink(outf); unlink(errf); return 0; }

    /* Apps Script answers a POST with 302 -> googleusercontent. Some wget builds re-POST the redirect (405).
     * The POST itself was already processed; fetch the reply from the Location URL with a plain GET. */
    char *eb = (char *)malloc(8192);
    int ok = -1;
    if (eb) {
        size_t en = 0;
        if (read_file(errf, eb, 8192, &en) == 0) {
            char *loc = NULL, *p = eb;
            while ((p = strcasestr(p, "location:")) != NULL) { loc = p + 9; break; }
            if (loc) {
                while (*loc == ' ') loc++;
                size_t l = strcspn(loc, "\r\n ");
                char url[1600];
                if (l > 0 && l < sizeof url && (!strncmp(loc, "https://", 8) || !strncmp(loc, "http://127.0.0.1", 16))) {
                    memcpy(url, loc, l); url[l] = 0;
                    unlink(outf);
                    int rc2;
                    if (!strcmp(c->client, "curl")) {
                        char *argv[] = { "curl", "-sS", "--max-time", tos, "-o", outf, url, NULL };
                        rc2 = run_cmd(argv, errf, c->http_timeout);
                    } else {
                        char *argv[] = { "wget", "-q", "-O", outf, "-T", tos, url, NULL };
                        rc2 = run_cmd(argv, errf, c->http_timeout);
                    }
                    if (rc2 == 0 && read_file(outf, resp, cap, &n) == 0 && looks_like_reply(resp)) ok = 0;
                }
            }
        }
        free(eb);
    }
    if (ok != 0) LOGW("cloud request failed (client rc=%d, %zu bytes reply)", rc, n);
    unlink(outf); unlink(errf);
    return ok;
}

/* ------------------------------------------------------------- the cycle */
typedef struct {
    int  fail_streak;
    int  daemon_ok;
    long long backlog;
    long long last_sync_ms;
    time_t started;
    int  cloud;              /* Fix 6e1: result of the last sync attempt: 0 none yet, 1 ok, 2 failed (-> net.cloud_ok null/true/false) */
    long long net_slow_ms;   /* Fix 6e1: mono time of the last dhcp scan + internet probe (0 = never) */
    int  dhcp_c, inet_c;     /* Fix 6e1: their cached results, -1 unknown */
} rt_t;

static long long mono_ms(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int valid_name(const char *s, int allow_dot)
{
    size_t n = strlen(s);
    if (n == 0 || n > 48) return 0;
    for (; *s; s++) if (!(islower((unsigned char)*s) || isdigit((unsigned char)*s) || *s == '_' || (allow_dot && *s == '.'))) return 0;
    return 1;
}
static int valid_id(const char *s, char prefix)
{
    if (s[0] != prefix || !s[1] || strlen(s) > 10) return 0;
    for (const char *p = s + 1; *p; p++) if (!isdigit((unsigned char)*p)) return 0;
    return 1;
}

/* ---- commands (contract C): flat body, 202 queued, then poll GET /api/command/<id> ---- */

/* copy the scalar member `key` of the cloud object as raw JSON: ,"to":<raw>. Objects/arrays and long values are refused. */
static int add_scalar(buf_t *b, const char *vs, const char *ve, const char *key, const char *to)
{
    const char *x, *y;
    if (!js_member(vs, ve, key, &x, &y)) return 0;
    if (x >= y || *x == '{' || *x == '[' || (y - x) > 64 || ((y - x) == 4 && !memcmp(x, "null", 4))) return 0;
    b_printf(b, ",\"%s\":", to); b_addn(b, x, (size_t)(y - x));
    return 1;
}

/* cloud command -> flat daemon command. The cloud (code.gs) still uses its old names; they are mapped here:
 *   args.channel -> channel, args.value -> value, args.duration_s -> duration_s,
 *   args.alarm -> value (ack_alarm), args.minutes -> value (mute_alarm), cmd feed_request -> feed_start. */
static int flatten_command(buf_t *out, const char *id, const char *cmd, const char *vs, const char *ve)
{
    const char *ax, *ay;
    int has_args = js_member(vs, ve, "args", &ax, &ay) && *ax == '{';
    b_reset(out);
    b_add(out, "{\"id\":"); b_jstr(out, id);
    b_add(out, ",\"cmd\":"); b_jstr(out, !strcmp(cmd, "feed_request") ? "feed_start" : cmd);
    if (has_args) {
        add_scalar(out, ax, ay, "channel", "channel");
        if (!add_scalar(out, ax, ay, "value", "value")) {
            if (!add_scalar(out, ax, ay, "alarm", "value")) add_scalar(out, ax, ay, "minutes", "value");
        }
        add_scalar(out, ax, ay, "duration_s", "duration_s");
    }
    b_add(out, "}");
    return out->over ? -1 : 0;
}

static void sleep_ms(int ms) { struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L }; nanosleep(&ts, NULL); }

/* ask the daemon once about a command that is forwarded but has no result yet. 1 = result known now. */
static int poll_command(const conf_t *c, ring_t *r, char *scratch, size_t scap)
{
    char path[64]; size_t rl = 0; int st = 0;
    snprintf(path, sizeof path, "/api/command/%s", r->id);
    if (daemon_http(c, "GET", path, NULL, 0, scratch, scap, &rl, &st) != 0) return 0;      /* daemon down: try later */
    const char *ra = scratch, *rb = scratch + rl, *x, *y; long long t; char state[16] = "", m[96] = "";
    if (st == 404) {                                    /* the daemon forgot it (restart): never replay */
        r->ok = 2; r->applied_at = (long long)time(NULL); scopy(r->msg, sizeof r->msg, "daemon no longer knows this command; outcome unknown");
        return 1;
    }
    if (st != 200 || !js_member(ra, rb, "state", &x, &y) || !js_str(x, y, state, sizeof state)) return 0;
    if (!strcmp(state, "queued")) return 0;
    if (js_member(ra, rb, "applied_at", &x, &y) && js_ll(x, y, &t) && t > 1500000000LL) r->applied_at = t; else r->applied_at = (long long)time(NULL);
    if (js_member(ra, rb, "msg", &x, &y) && js_str(x, y, m, sizeof m)) scopy(r->msg, sizeof r->msg, m);
    if (!strcmp(state, "applied")) r->ok = 1;
    else if (!strcmp(state, "expired")) { r->ok = 3; if (!r->msg[0]) scopy(r->msg, sizeof r->msg, "daemon: expired (not executed)"); }
    else { r->ok = 0; if (!r->msg[0]) snprintf(r->msg, sizeof r->msg, "daemon: %s", state); }
    return 1;
}

/* ---- settings (contract E): cloud {id:"S<n>", name, value} -> GET /api/settings (version) -> PUT {"base_version":V, key:value} ----
 * The cloud (code.gs) still queues ONE name/value at a time. The daemon merges a partial PUT, so one key never resets the others.
 * Names the agent accepts (nothing is invented; every key is checked against the document the daemon just returned):
 *   - a flat key of the daemon schema (`storage/settings_schema.md`), e.g. target_c, cycle_on_s, pad_enable. It must exist in
 *     GET /api/settings and be a scalar there, and the value must have the same JSON type as the current one;
 *   - fans.<1..16>.<installed|role|mode|group|offset_c>  ->  {"fans":[{"id":N,"<field>":v}]}  (the daemon merges fans by id);
 *   - a few contract-E names with the SAME unit as a flat key (table below).
 * Never accepted: the counters (version, revision, schema_version, base_version) and the arrays (curve, lights, light_prog, fans). */
static const struct { const char *cloud, *flat; } SET_ALIAS[] = {
    { "temp.target_c", "target_c" },           { "temp.step_c", "temp_step_c" },
    { "temp.hysteresis_c", "temp_hyst_c" },    { "temp.min_on_s", "temp_min_on_s" },
    { "temp.min_off_s", "temp_min_off_s" },    { "temp.start_delay_s", "temp_start_delay_s" },
    { "temp.rotate", "temp_rotate" },          { "cycle.stagger_s", "cycle_stagger_s" },
    { "limits.critical_temp_c", "critical_c" },{ "limits.sensor_lost_s", "sensor_lost_s" },
};
static const char *const SET_FAN_FIELD[] = { "installed", "role", "mode", "group", "offset_c", NULL };
static const char *const SET_NEVER[] = { "version", "revision", "schema_version", "base_version", NULL };

enum { VT_BAD, VT_NUM, VT_BOOL, VT_STR };
static int val_type(const char *vs, const char *ve)
{
    size_t n = (size_t)(ve - vs);
    if (n == 0) return VT_BAD;
    if (*vs == '"') return (n >= 2 && ve[-1] == '"') ? VT_STR : VT_BAD;
    if (js_true(vs, ve) || (n == 5 && !memcmp(vs, "false", 5))) return VT_BOOL;
    for (const char *p = vs; p < ve; p++) if (!(isdigit((unsigned char)*p) || *p == '-' || *p == '+' || *p == '.' || *p == 'e' || *p == 'E')) return VT_BAD;
    char t[40]; if (n >= sizeof t) return VT_BAD;
    memcpy(t, vs, n); t[n] = 0;
    char *endp; errno = 0; strtod(t, &endp);
    return (*endp == 0 && !errno) ? VT_NUM : VT_BAD;
}
static int in_list(const char *const *l, const char *s) { for (; *l; l++) if (!strcmp(*l, s)) return 1; return 0; }

/* append  "<key>":<value>  (value re-encoded if it is a string). Returns NULL or an error text. */
static const char *put_member(buf_t *f, const char *key, const char *raw, size_t rawlen)
{
    b_printf(f, "\"%s\":", key);
    if (*raw == '"') { char tmp[72]; if (!js_str(raw, raw + rawlen, tmp, sizeof tmp)) return "agent: bad string value"; b_jstr(f, tmp); }
    else b_addn(f, raw, rawlen);
    return f->over ? "agent: setting too long" : NULL;
}

/* name + value + the document the daemon returned -> the PUT members (without base_version). NULL = ok, else the refusal text. */
static const char *map_setting(buf_t *f, const char *name, const char *raw, size_t rawlen, const char *doc, const char *docend)
{
    int vt = val_type(raw, raw + rawlen);
    if (vt == VT_BAD) return "agent: value must be a number, true/false or a string";
    if (!strncmp(name, "fans.", 5)) {
        const char *q = name + 5; char *e; long id = strtol(q, &e, 10);
        if (e == q || *e != '.' || id < 1 || id > 16) return "agent: fan setting must be fans.<1..16>.<field>";
        const char *fld = e + 1;
        if (!in_list(SET_FAN_FIELD, fld)) return "agent: unknown fan field (installed, role, mode, group, offset_c)";
        int want = !strcmp(fld, "installed") ? VT_BOOL : (!strcmp(fld, "role") || !strcmp(fld, "mode")) ? VT_STR : VT_NUM;
        if (vt != want) return "agent: wrong value type for this fan field";
        b_printf(f, "\"fans\":[{\"id\":%ld,", id);
        const char *er = put_member(f, fld, raw, rawlen);
        b_add(f, "}]");
        return er;
    }
    const char *flat = name;
    if (strchr(name, '.')) {
        flat = NULL;
        for (size_t i = 0; i < sizeof SET_ALIAS / sizeof SET_ALIAS[0]; i++) if (!strcmp(name, SET_ALIAS[i].cloud)) flat = SET_ALIAS[i].flat;
        if (!flat) return "agent: unknown setting name (see storage/settings_schema.md)";
    }
    if (in_list(SET_NEVER, flat)) return "agent: this key is not a setting";
    const char *x, *y;
    if (!js_member(doc, docend, flat, &x, &y)) return "agent: unknown setting name (not in the daemon settings)";
    if (*x == '[' || *x == '{') return "agent: not a single-value setting (curve, lights, light_prog, fans)";
    if (val_type(x, y) != vt) return "agent: wrong value type for this setting";
    return put_member(f, flat, raw, rawlen);
}

static void set_result(ring_t *r, int ok, const char *msg)
{
    r->ok = ok; r->applied_at = (long long)time(NULL);
    scopy(r->msg, sizeof r->msg, msg);
}

/* the string members of a JSON array, joined with "," */
static void join_strs(char *out, size_t cap, const char *vs, const char *ve)
{
    const char *it = NULL, *es, *ee; char t[40]; size_t o = 0;
    out[0] = 0;
    if (vs >= ve || *vs != '[') return;
    while (js_arr_next(vs, ve, &it, &es, &ee)) {
        if (!js_str(es, ee, t, sizeof t)) continue;
        int n = snprintf(out + o, cap - o, "%s%s", o ? "," : "", t);
        if (n < 0 || (size_t)n >= cap - o) break;
        o += (size_t)n;
    }
}

/* One cloud setting -> the daemon. The caller already saved "forwarding" (done=0) durably.
 * A refused PUT changes nothing, so the single retry after a 409 can never apply twice. */
static void forward_setting(const conf_t *c, ring_t *r, const char *vs, const char *ve, const char *name, char *scratch, size_t scap)
{
    const char *x, *y;
    if (!js_member(vs, ve, "value", &x, &y) || x >= y || *x == '{' || *x == '[' || (y - x) > 64 || ((y - x) == 4 && !memcmp(x, "null", 4))) {
        set_result(r, 0, "agent: setting has no usable value"); return;
    }
    char raw[72]; size_t rawlen = (size_t)(y - x); memcpy(raw, x, rawlen); raw[rawlen] = 0;

    for (int attempt = 0; attempt < 2; attempt++) {
        size_t rl = 0; int st = 0;
        if (daemon_http(c, "GET", "/api/settings", NULL, 0, scratch, scap, &rl, &st) != 0) { set_result(r, 0, "agent: daemon unreachable; setting not sent"); return; }
        long long ver;
        if (st != 200 || !js_member(scratch, scratch + rl, "version", &x, &y) || !js_ll(x, y, &ver)) {
            char m[96]; snprintf(m, sizeof m, "daemon: cannot read settings (HTTP %d)", st); set_result(r, 0, m); return;
        }
        buf_t pb; b_init(&pb, 1024);
        if (!pb.p) { set_result(r, 0, "agent: out of memory"); return; }
        b_printf(&pb, "{\"base_version\":%lld,", ver);
        const char *err = map_setting(&pb, name, raw, rawlen, scratch, scratch + rl);
        if (err || b_add(&pb, "}") != 0) { free(pb.p); set_result(r, 0, err ? err : "agent: cannot build setting"); return; }

        int rc = daemon_http(c, "PUT", "/api/settings", pb.p, pb.n, scratch, scap, &rl, &st);
        free(pb.p);
        if (rc != 0) { set_result(r, 2, "agent: lost contact with the daemon during the PUT; outcome unknown"); return; }
        const char *ra = scratch, *rb = scratch + rl; long long t;
        int okj = js_member(ra, rb, "ok", &x, &y) && js_true(x, y);
        if (st == 409 && attempt == 0) { LOGI("setting %s: settings changed meanwhile (409), reading again", name); continue; }
        if (st == 200 && okj) {
            char m[96] = "applied", cl[64] = "", un[64] = "";
            if (js_member(ra, rb, "clamped", &x, &y)) join_strs(cl, sizeof cl, x, y);
            if (js_member(ra, rb, "unknown", &x, &y)) join_strs(un, sizeof un, x, y);
            if (un[0]) { snprintf(m, sizeof m, "daemon ignored: %s", un); set_result(r, 0, m); return; }
            if (cl[0]) snprintf(m, sizeof m, "applied; clamped: %s", cl);
            set_result(r, 1, m);
            if (js_member(ra, rb, "applied_at", &x, &y) && js_ll(x, y, &t) && t > 1500000000LL) r->applied_at = t;
            return;
        }
        char m[96] = "";
        if (js_member(ra, rb, "msg", &x, &y)) js_str(x, y, m, sizeof m);
        if (!m[0] && js_member(ra, rb, "error", &x, &y)) js_str(x, y, m, sizeof m);
        if (!m[0]) snprintf(m, sizeof m, "daemon: HTTP %d", st);
        if (st == 409) { char m2[96]; snprintf(m2, sizeof m2, "not applied: settings kept changing (%s)", m); set_result(r, 0, m2); return; }
        set_result(r, 0, m);
        return;
    }
}

/* forward one command/setting object to the daemon. AT MOST ONCE. */
/* returns 1 if a new request was handled (so a report is now pending), 0 if ignored/duplicate */
static int forward_one(const conf_t *c, state_t *s, const char *vs, const char *ve, int is_setting, char *scratch, size_t scap)
{
    char id[32] = "", nm[64] = "";
    const char *a, *b;
    if (!js_member(vs, ve, "id", &a, &b) || !js_str(a, b, id, sizeof id) || !valid_id(id, is_setting ? 'S' : 'C')) {
        LOGW("ignoring request with bad id"); return 0;
    }
    ring_t *r = ring_find(s, id);
    if (r) { LOGV("%s already handled, not forwarding again", id); return 0; }
    r = ring_add(s, id);
    int fmt_ok = js_member(vs, ve, is_setting ? "name" : "cmd", &a, &b) && js_str(a, b, nm, sizeof nm)
                 && valid_name(nm, is_setting) && (ve - vs) < 1500;
    if (!fmt_ok) {
        r->done = 1; r->ok = 0; r->applied_at = (long long)time(NULL); scopy(r->msg, sizeof r->msg, "agent: malformed request refused");
        s->dirty = 1; state_save(c, s); return 1;
    }
    r->done = 0;                                   /* mark BEFORE forwarding, and make it durable */
    state_save(c, s);

    if (is_setting) {                              /* GET version, PUT merge (contract E); result is known at once */
        forward_setting(c, r, vs, ve, nm, scratch, scap);
        r->done = 1; r->reported = 0; s->dirty = 1; state_save(c, s);
        LOGI("setting %s (%s) -> %s", id, nm, r->ok == 1 ? "applied" : r->ok == 2 ? "outcome unknown" : "refused/failed");
        return 1;
    }
    char *resp = scratch; size_t rl = 0; int st = 0, rc;
    {
        buf_t fb; b_init(&fb, 512);
        if (!fb.p || flatten_command(&fb, id, nm, vs, ve) != 0) {
            free(fb.p);
            r->done = 1; r->ok = 0; r->applied_at = (long long)time(NULL); scopy(r->msg, sizeof r->msg, "agent: cannot build command");
            s->dirty = 1; state_save(c, s); return 1;
        }
        rc = daemon_http(c, "POST", "/api/command", fb.p, fb.n, resp, scap, &rl, &st);
        free(fb.p);
    }
    r->applied_at = (long long)time(NULL);
    if (rc != 0) {
        r->ok = 0; scopy(r->msg, sizeof r->msg, "agent: daemon unreachable");
    } else {
        const char *ra = resp, *rb = resp + rl, *x, *y; long long t;
        int ok = (st >= 200 && st < 300) && js_member(ra, rb, "ok", &x, &y) && js_true(x, y);
        char m[96] = "", state[16] = "";
        if (js_member(ra, rb, "state", &x, &y)) js_str(x, y, state, sizeof state);
        if (ok && st == 202 && !strcmp(state, "queued")) {
            /* accepted: the daemon has the id now. Make that durable, THEN wait for the engine's result. */
            r->done = 2; r->ok = 0; s->dirty = 1; state_save(c, s);
            for (int i = 0; i < 50 && !g_stop; i++) {              /* up to ~10 s, engine tick is 1 s */
                sleep_ms(200);
                if (poll_command(c, r, scratch, scap)) { r->done = 1; break; }
            }
            if (r->done == 2) LOGI("command %s still queued at the daemon; result will be reported on a later sync", id);
            r->reported = 0; s->dirty = 1; state_save(c, s);
            if (r->done == 1) LOGI("command %s -> %s", id, r->ok == 1 ? "applied" : "rejected/expired/unknown");
            return 1;
        }
        r->ok = ok ? 1 : 0;
        if (js_member(ra, rb, "applied_at", &x, &y) && js_ll(x, y, &t) && t > 1500000000LL) r->applied_at = t;
        if ((js_member(ra, rb, "msg", &x, &y) || js_member(ra, rb, "error", &x, &y)) && js_str(x, y, m, sizeof m)) scopy(r->msg, sizeof r->msg, m);
        else if (!ok) snprintf(r->msg, sizeof r->msg, "daemon: HTTP %d", st);
    }
    r->done = 1; r->reported = 0;
    s->dirty = 1;
    state_save(c, s);
    LOGI("command %s -> %s", id, r->ok == 1 ? "applied" : "refused/failed");
    return 1;
}

static void build_applied(buf_t *b, const state_t *s)
{
    int first = 1;
    for (int i = 0; i < RING_N; i++) {
        const ring_t *r = &s->ring[i];
        if (!r->used || r->done != 1 || r->reported) continue;
        if (!first) b_add(b, ",");
        first = 0;
        b_add(b, "{\"id\":"); b_jstr(b, r->id);
        b_printf(b, ",\"ok\":%s,\"applied_at\":%lld", r->ok == 1 ? "true" : "false", r->applied_at);
        if (r->ok == 2) b_add(b, ",\"state\":\"unknown\"");
        else if (r->ok == 3) b_add(b, ",\"state\":\"expired\"");
        b_add(b, ",\"msg\":"); b_jstr(b, r->msg);
        b_add(b, "}");
    }
}

/* returns 0 = cycle ok, -1 = failed (cloud side); *again = run next cycle without sleeping */
/* ==================================================================== Fix 6e1: the state the agent forwards
 * The daemon owns /api/state. It has no network layer and does not know the agent or the device id, so those keys come
 * null. The agent fills ONLY what it can really read on this board, and only these keys:
 *   net{eth0,ip,gw,dhcp,internet,cloud_ok}   board.agent   board.device_id
 * Anything it cannot read stays null (never a guess). Everything else in the daemon's state is passed through byte for byte. */
typedef struct {
    char eth[8];            /* "UP" | "DOWN" | "" = unknown */
    char ip[20], gw[20];    /* dotted IPv4, "" = none / unknown */
    int  dhcp;              /* 1 DHCP, 0 static, -1 unknown */
    int  internet;          /* 1 reachable, 0 not, -1 not checked */
} netinfo_t;

static int read_line_file(const char *path, char *dst, size_t cap)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(dst, (int)cap, f)) { fclose(f); return -1; }
    fclose(f);
    size_t n = strlen(dst);
    while (n && (dst[n - 1] == '\n' || dst[n - 1] == '\r' || dst[n - 1] == ' ')) dst[--n] = 0;
    return 0;
}

/* link state: /sys/class/net/<if>/operstate ("up", "down", "lowerlayerdown"); "unknown" falls back to carrier */
static void net_link(const conf_t *c, netinfo_t *ni)
{
    char path[300], v[32];
    ni->eth[0] = 0;
    snprintf(path, sizeof path, "%s/%s/operstate", c->net_sys, c->net_iface);
    if (read_line_file(path, v, sizeof v) != 0) return;
    if (!strcmp(v, "up")) scopy(ni->eth, sizeof ni->eth, "UP");
    else if (!strcmp(v, "down") || !strcmp(v, "lowerlayerdown")) scopy(ni->eth, sizeof ni->eth, "DOWN");
    else if (!strcmp(v, "unknown")) {
        snprintf(path, sizeof path, "%s/%s/carrier", c->net_sys, c->net_iface);
        if (read_line_file(path, v, sizeof v) == 0) scopy(ni->eth, sizeof ni->eth, v[0] == '1' ? "UP" : (v[0] == '0' ? "DOWN" : ""));
    }
}

/* IPv4 address of the interface, as the kernel has it right now */
static void net_addr(const conf_t *c, netinfo_t *ni)
{
    ni->ip[0] = 0;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    struct ifreq ifr; memset(&ifr, 0, sizeof ifr);
    scopy(ifr.ifr_name, sizeof ifr.ifr_name, c->net_iface);
    if (ioctl(fd, SIOCGIFADDR, &ifr) == 0 && ifr.ifr_addr.sa_family == AF_INET) {
        struct sockaddr_in *sin = (struct sockaddr_in *)&ifr.ifr_addr;
        if (sin->sin_addr.s_addr != 0) inet_ntop(AF_INET, &sin->sin_addr, ni->ip, sizeof ni->ip);
    }
    close(fd);
}

/* default gateway of the interface: /proc/net/route, destination 0 + mask 0, flags UP|GATEWAY, lowest metric */
static void net_gateway(const conf_t *c, netinfo_t *ni)
{
    ni->gw[0] = 0;
    FILE *f = fopen(c->net_route, "r");
    if (!f) return;
    char line[256]; long best = -1;
    if (!fgets(line, sizeof line, f)) { fclose(f); return; }               /* header */
    while (fgets(line, sizeof line, f)) {
        char ifn[32]; unsigned long dest, gw, mask; unsigned flags; int metric;
        if (sscanf(line, "%31s %lx %lx %x %*s %*s %d %lx", ifn, &dest, &gw, &flags, &metric, &mask) != 6) continue;
        if (strcmp(ifn, c->net_iface) || dest != 0 || mask != 0 || (flags & 3u) != 3u || gw == 0) continue;
        if (best < 0 || metric < best) {
            struct in_addr a; a.s_addr = (in_addr_t)gw;                    /* the kernel prints the raw in_addr word */
            if (inet_ntop(AF_INET, &a, ni->gw, sizeof ni->gw)) best = metric;
        }
    }
    fclose(f);
}

/* DHCP or static: (a) the "iface <if> inet dhcp|static" line of /etc/network/interfaces, else (b) a running DHCP client that
 * names the interface on its command line (udhcpc / dhclient / dhcpcd). Neither found = unknown (-1), never a guess. */
static int net_dhcp_scan(const conf_t *c)
{
    FILE *f = fopen(c->net_ifaces, "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            char a[32], b[32], m[32], r[32];
            if (sscanf(line, " %31s %31s %31s %31s", a, b, m, r) == 4 && !strcmp(a, "iface") && !strcmp(b, c->net_iface) && !strcmp(m, "inet")) {
                fclose(f);
                if (!strcmp(r, "dhcp")) return 1;
                if (!strcmp(r, "static")) return 0;
                return -1;                                                   /* manual / loopback / other */
            }
        }
        fclose(f);
    }
    DIR *d = opendir(c->net_proc);
    if (!d) return -1;
    struct dirent *e; int found = 0;
    while (!found && (e = readdir(d)) != NULL) {
        const char *q = e->d_name; int num = (*q != 0);
        for (; *q; q++) if (!isdigit((unsigned char)*q)) num = 0;
        if (!num) continue;
        char path[512], cmd[512]; snprintf(path, sizeof path, "%s/%.32s/cmdline", c->net_proc, e->d_name);
        FILE *cf = fopen(path, "r");
        if (!cf) continue;
        size_t n = fread(cmd, 1, sizeof cmd - 1, cf); fclose(cf); cmd[n] = 0;
        if (!n) continue;
        const char *base = strrchr(cmd, '/'); base = base ? base + 1 : cmd;
        if (strcmp(base, "udhcpc") && strcmp(base, "dhclient") && strcmp(base, "dhcpcd") && strcmp(base, "dhcpcd5")) continue;
        for (size_t off = strlen(cmd) + 1; off < n; off += strlen(cmd + off) + 1) if (!strcmp(cmd + off, c->net_iface)) { found = 1; break; }
    }
    closedir(d);
    return found ? 1 : -1;
}

/* TCP connect only (nothing is sent) to the IPv4:port the installer chose. Not configured = not checked. 3 s limit. */
static int tcp_probe(const char *spec)
{
    char host[32]; const char *colon = strrchr(spec, ':');
    if (!colon || colon == spec || (size_t)(colon - spec) >= sizeof host) return -1;
    memcpy(host, spec, (size_t)(colon - spec)); host[colon - spec] = 0;
    int port = atoi(colon + 1);
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port);
    if (port < 1 || port > 65535 || inet_pton(AF_INET, host, &a.sin_addr) != 1) return -1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int fl = fcntl(fd, F_GETFL, 0); fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int ok = 0;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0) ok = 1;
    else if (errno == EINPROGRESS) {
        fd_set w; FD_ZERO(&w); FD_SET(fd, &w); struct timeval tv = { 3, 0 };
        if (select(fd + 1, NULL, &w, NULL, &tv) > 0) { int err = 1; socklen_t l = sizeof err; if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &l) == 0 && err == 0) ok = 1; }
    }
    close(fd);
    return ok;
}

/* The cheap facts (link, address, gateway) are read every time; the slower ones (process scan, TCP probe) at most every net_check_s. */
static void net_collect(const conf_t *c, rt_t *rt, netinfo_t *ni)
{
    memset(ni, 0, sizeof *ni);
    net_link(c, ni); net_addr(c, ni); net_gateway(c, ni);
    long long now = mono_ms();
    if (rt->net_slow_ms == 0 || now - rt->net_slow_ms >= (long long)c->net_check_s * 1000) {
        rt->dhcp_c = net_dhcp_scan(c);
        if (!c->inet_probe[0]) rt->inet_c = -1;
        else if (!ni->ip[0]) rt->inet_c = 0;                                  /* no address = no internet: a fact, not a guess */
        else rt->inet_c = tcp_probe(c->inet_probe);
        rt->net_slow_ms = now ? now : 1;
    }
    ni->dhcp = rt->dhcp_c; ni->internet = rt->inet_c;
}

/* the net{} object. cloud_ok: null before the first sync attempt, then true / false = the last attempt worked / failed */
static void net_json(buf_t *b, const netinfo_t *ni, int cloud)
{
    b_add(b, "{\"eth0\":");  if (ni->eth[0]) b_jstr(b, ni->eth); else b_add(b, "null");
    b_add(b, ",\"ip\":");    if (ni->ip[0]) b_jstr(b, ni->ip); else b_add(b, "null");
    b_add(b, ",\"gw\":");    if (ni->gw[0]) b_jstr(b, ni->gw); else b_add(b, "null");
    b_add(b, ",\"dhcp\":");  b_add(b, ni->dhcp < 0 ? "null" : (ni->dhcp ? "true" : "false"));
    b_add(b, ",\"internet\":"); b_add(b, ni->internet < 0 ? "null" : (ni->internet ? "true" : "false"));
    b_add(b, ",\"cloud_ok\":"); b_add(b, cloud == 0 ? "null" : (cloud == 1 ? "true" : "false"));
    b_add(b, "}");
}

/* Copy the JSON object [obj,oend) to out with the given members set to the given raw JSON values: a member that exists is
 * replaced where it stands, one that does not exist is added at the end. Everything else is copied byte for byte.
 * Returns 0, or -1 when [obj,oend) is not one JSON object. */
static int js_obj_set(buf_t *out, const char *obj, const char *oend, int n, const char *const *keys, const char *const *raws)
{
    const char *vs[4], *ve[4]; int found[4], order[4], i, j;
    if (n < 1 || n > 4) return -1;
    obj = js_ws(obj, oend);
    if (obj >= oend || *obj != '{') return -1;
    const char *end = js_skip_val(obj, oend);
    if (!end || end[-1] != '}') return -1;
    for (i = 0; i < n; i++) { found[i] = js_member(obj, end, keys[i], &vs[i], &ve[i]); order[i] = i; }
    for (i = 0; i < n; i++) for (j = i + 1; j < n; j++)                        /* by position in the text */
        if ((found[order[j]] && !found[order[i]]) || (found[order[i]] && found[order[j]] && vs[order[j]] < vs[order[i]])) { int t = order[i]; order[i] = order[j]; order[j] = t; }
    const char *pos = obj;
    for (i = 0; i < n; i++) {
        int k = order[i];
        if (!found[k]) continue;
        b_addn(out, pos, (size_t)(vs[k] - pos)); b_add(out, raws[k]); pos = ve[k];
    }
    const char *close = end - 1, *q = close;                                    /* *close == '}' */
    int empty = 1;                                                              /* nothing but spaces between { and } */
    for (const char *z = obj + 1; z < close; z++) if (!isspace((unsigned char)*z)) { empty = 0; break; }
    while (q > pos && isspace((unsigned char)q[-1])) q--;
    b_addn(out, pos, (size_t)(q - pos));
    for (i = 0; i < n; i++) {
        if (found[i]) continue;
        if (!empty) b_add(out, ",");
        empty = 0;
        b_add(out, "\""); b_add(out, keys[i]); b_add(out, "\":"); b_add(out, raws[i]);
    }
    b_addn(out, close, 1);
    return out->over ? -1 : 0;
}

static void json_quote(char *dst, size_t cap, const char *s)
{
    size_t o = 0;
    if (cap < 3) { if (cap) dst[0] = 0; return; }
    dst[o++] = '"';
    for (; *s && o + 7 < cap; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') { dst[o++] = '\\'; dst[o++] = (char)ch; }
        else if (ch < 0x20 || ch == 0x7f) o += (size_t)snprintf(dst + o, cap - o, "\\u%04x", ch);
        else dst[o++] = (char)ch;
    }
    dst[o++] = '"'; dst[o] = 0;
}

/* st[0..n): the daemon's /api/state body. out: the same document with net{}, board.agent and board.device_id filled.
 * tmp, tmp2: scratch buffers. Returns 0, or -1 when the daemon's text is not one JSON object or the result is over MAX_STATE. */
static int build_state(const conf_t *c, const rt_t *rt, const netinfo_t *ni, const char *st, size_t n, buf_t *out, buf_t *tmp, buf_t *tmp2)
{
    char agent[64], devid[160]; const char *vs, *ve;
    json_quote(agent, sizeof agent, AGENT_VERSION); json_quote(devid, sizeof devid, c->device_id);
    b_reset(tmp); net_json(tmp, ni, rt->cloud);
    const char *bkeys[2] = { "device_id", "agent" }, *braws[2] = { devid, agent };
    b_reset(tmp2);
    if (js_member(st, st + n, "board", &vs, &ve) && *vs == '{') { if (js_obj_set(tmp2, vs, ve, 2, bkeys, braws) != 0) return -1; }
    else {   /* one array: begin and end must point into the SAME object ("{}" twice may be two literals) */
        static const char empty_obj[] = "{}";
        if (js_obj_set(tmp2, empty_obj, empty_obj + 2, 2, bkeys, braws) != 0) return -1;
    }
    /* the scratch buffer for net{} is needed intact while board{} is built, so net{} lives in tmp and board{} in tmp2 */
    const char *keys[2] = { "net", "board" }, *raws[2] = { tmp->p, tmp2->p };
    b_reset(out);
    if (js_obj_set(out, st, st + n, 2, keys, raws) != 0) return -1;
    return out->n > MAX_STATE ? -1 : 0;
}

static int cycle(const conf_t *c, state_t *s, rt_t *rt, buf_t *req, buf_t *app, buf_t *evb,
                 char *dresp, char *cresp, int *again)
{
    *again = 0;
    long long t0 = mono_ms();

    /* ---- 1. poll the daemon -------------------------------------------------- */
    char path[96]; size_t dl = 0; int dst = 0;
    snprintf(path, sizeof path, "/api/events?since=%lld&max=%d", s->cursor, c->batch_max);
    int drc = daemon_http(c, "GET", path, NULL, 0, dresp, MAX_DAEMON_RESP, &dl, &dst);
    const char *evs = NULL, *eve = NULL;
    char depoch[48] = ""; long long oldest = 0, dlast = -1;
    rt->daemon_ok = (drc == 0 && dst == 200);
    if (rt->daemon_ok) {
        const char *ro = dresp, *re = dresp + dl, *x, *y; long long t;
        if (js_member(ro, re, "epoch", &x, &y)) { if (!js_str(x, y, depoch, sizeof depoch)) { snprintf(depoch, sizeof depoch, "%.*s", (int)(y - x) < 40 ? (int)(y - x) : 40, x); } }
        if (js_member(ro, re, "oldest_seq", &x, &y) && js_ll(x, y, &t)) oldest = t;
        if (js_member(ro, re, "last_seq", &x, &y) && js_ll(x, y, &t)) dlast = t;
        if (!js_member(ro, re, "events", &evs, &eve) || *evs != '[') { evs = eve = NULL; rt->daemon_ok = 0; }
    } else {
        LOGW("daemon poll failed (rc=%d http=%d)", drc, dst);
    }
    if (rt->daemon_ok && depoch[0] && strcmp(depoch, s->epoch)) {
        if (s->epoch[0]) { LOGW("daemon epoch changed (%s -> %s): restarting from its first event", s->epoch, depoch); s->cursor = 0; }
        scopy(s->epoch, sizeof s->epoch, depoch);
        s->dirty = 1; state_save(c, s);
        if (s->cursor == 0 && evs) { evs = eve = NULL; *again = 1; }       /* re-poll with since=0 */
    }
    if (rt->daemon_ok && oldest > 0 && s->cursor + 1 < oldest) {
        long long gap = oldest - s->cursor - 1;
        LOGW("daemon no longer holds %lld events (buffer overran during outage)", gap);
        s->lost += gap; s->cursor = oldest - 1; s->dirty = 1;
    }

    /* ---- 1b. commands forwarded earlier whose result was still missing: ask the daemon once each */
    static char pbuf[4096];                         /* NOT dresp: the event list still lives there */
    if (rt->daemon_ok)
        for (int i = 0; i < RING_N; i++)
            if (s->ring[i].used && s->ring[i].done == 2 && poll_command(c, &s->ring[i], pbuf, sizeof pbuf)) {
                s->ring[i].done = 1; s->ring[i].reported = 0; s->dirty = 1; state_save(c, s);
            }

    /* ---- 2. applied reports + health (built first so we know how much room events get) -------- */
    b_reset(app);
    build_applied(app, s);

    /* ---- 3. events (decimate telemetry to 1/period, size-limited) ------------------ */
    b_reset(evb);
    long long consumed = s->cursor, last_included = -1, bucket = s->tel_bucket;
    int included = 0, returned = 0, stopped_early = 0;
    size_t budget = MAX_BODY - 2048 - app->n - 1024;
    if (evs) {
        const char *it = NULL, *es, *ee;
        while (js_arr_next(evs, eve, &it, &es, &ee)) {
            returned++;
            const char *x, *y; long long id, ts = 0;
            if (*es != '{' || !js_member(es, ee, "seq", &x, &y) || !js_ll(x, y, &id)) continue;      /* not an event: skip */
            const char *seqv = x;  /* start of the seq value */
            if (id <= s->cursor) continue;
            int is_tel = 0; char kind[24] = "";
            if (js_member(es, ee, "kind", &x, &y) && js_str(x, y, kind, sizeof kind) && !strcmp(kind, "telemetry")) is_tel = 1;
            if (js_member(es, ee, "ts", &x, &y)) js_ll(x, y, &ts);
            if (is_tel && ts > 1500000000LL) {
                long long bk = ts / c->tel_period;
                if (bk == bucket) { consumed = id; continue; }                                    /* decimated */
                bucket = bk;
            }
            size_t len = (size_t)(ee - es);
            if (evb->n + len + 2 > budget) { stopped_early = 1; break; }
            if (included) b_add(evb, ",");
            /* The cloud (code.gs) numbers events by "id"; the daemon (contract C) by "seq". Send seq as id. */
            const char *kq = seqv; while (kq > es && (kq[-1] == ':' || isspace((unsigned char)kq[-1]))) kq--;
            if (kq - es >= 6 && !memcmp(kq - 5, "\"seq\"", 5)) {
                b_addn(evb, es, (size_t)(kq - 5 - es)); b_add(evb, "\"id\""); b_addn(evb, kq, (size_t)(ee - kq));
            } else b_addn(evb, es, len);
            included++; last_included = id; consumed = id;
        }
    }
    int more = stopped_early || returned >= c->batch_max;
    rt->backlog = (dlast >= 0 && dlast > consumed) ? dlast - consumed : 0;

    /* ---- 4. assemble + POST ---------------------------------------------------------- */
    b_reset(req);
    b_add(req, "{\"key\":"); b_jstr(req, c->device_key);
    b_add(req, ",\"action\":\"sync\",\"device\":"); b_jstr(req, c->device_id);
    b_add(req, ",\"epoch\":"); b_jstr(req, depoch[0] ? depoch : s->epoch);
    b_printf(req, ",\"board_ts\":%lld,\"events\":[", (long long)time(NULL));
    b_addn(req, evb->p, evb->n);
    b_add(req, "],\"applied\":[");
    b_addn(req, app->p, app->n);
    b_printf(req, "],\"health\":{\"agent\":\"%s\",\"uptime_s\":%lld,\"start_ts\":%lld,\"daemon_ok\":%s,"
                  "\"backlog\":%lld,\"fail_streak\":%d,\"lost\":%lld,\"last_sync_ms\":%lld,\"cursor\":%lld}}",
             AGENT_VERSION, (long long)(time(NULL) - rt->started), s->start_ts, rt->daemon_ok ? "true" : "false",
             rt->backlog, rt->fail_streak, s->lost, rt->last_sync_ms, s->cursor);
    if (req->over) { LOGE("request buffer overflow (bug)"); return -1; }
    LOGV("sync: %d events (%zu B), %zu B applied-reports, cursor=%lld", included, evb->n, app->n, s->cursor);

    int rc = https_post(c, req->p, req->n, cresp, MAX_CLOUD_RESP);
    rt->last_sync_ms = mono_ms() - t0;
    if (rc != 0) { rt->fail_streak++; return -1; }

    /* ---- 5. interpret the reply ---------------------------------------------------- */
    const char *ro = cresp, *re = cresp + strlen(cresp), *x, *y;
    const char *ob = strchr(cresp, '{');
    if (!ob) { rt->fail_streak++; return -1; }
    ro = ob;
    if (!js_member(ro, re, "ok", &x, &y) || !js_true(x, y)) {
        char e[48] = "?"; if (js_member(ro, re, "err", &x, &y)) js_str(x, y, e, sizeof e);
        LOGE("cloud refused the request: %s", e);
        rt->fail_streak++; return -1;
    }
    rt->fail_streak = 0;
    long long acked = -1;
    if (js_member(ro, re, "acked_id", &x, &y)) js_ll(x, y, &acked);
    if (included > 0) {
        if (acked >= last_included) { s->cursor = consumed; s->tel_bucket = bucket; }
        else if (acked > s->cursor) { s->cursor = acked; *again = 1; }
        else { LOGW("cloud did not accept events (acked %lld)", acked); }
    } else if (consumed > s->cursor) { s->cursor = consumed; s->tel_bucket = bucket; }
    s->dirty = 1;

    if (js_member(ro, re, "applied_ack", &x, &y)) {
        const char *it = NULL, *es, *ee; char id[32];
        while (js_arr_next(x, y, &it, &es, &ee)) {
            if (js_str(es, ee, id, sizeof id)) { ring_t *r = ring_find(s, id); if (r) { r->reported = 1; } }
        }
    }
    int forwarded = 0;
    for (int pass = 0; pass < 2; pass++) {
        const char *k = pass ? "settings" : "commands";
        if (!js_member(ro, re, k, &x, &y)) continue;
        const char *it = NULL, *es, *ee; int cnt = 0;
        while (js_arr_next(x, y, &it, &es, &ee)) {
            if (*es != '{') continue;
            if (++cnt > MAX_CMDS_PER_SYNC) { LOGW("more than %d requests in one reply: rest left for next sync", MAX_CMDS_PER_SYNC); break; }
            if (forward_one(c, s, es, ee, pass, dresp, MAX_DAEMON_RESP)) forwarded++;
        }
    }
    time_t now = time(NULL);
    if (s->dirty && (forwarded || now - s->last_save >= c->state_save_s)) state_save(c, s);
    *again = *again || more || forwarded;
    if (included || forwarded) LOGI("synced: %d event(s) up, cursor=%lld, backlog=%lld, %d request(s) forwarded, %lld ms",
                                    included, s->cursor, rt->backlog, forwarded, rt->last_sync_ms);
    return 0;
}

/* -S: fetch the daemon's state, fill net{} / board.agent / board.device_id and print it (what the agent would forward).
 * For the installer ("is the network block right?") and for the tests. Exit 0 ok, 3 daemon unreachable / bad state. */
static int print_state_once(const conf_t *c)
{
    char *dresp = (char *)malloc(MAX_STATE + 1024);
    buf_t out, t1, t2; b_init(&out, MAX_STATE + 4096); b_init(&t1, 4096); b_init(&t2, 4096);
    if (!dresp || !out.p || !t1.p || !t2.p) { LOGE("out of memory"); return 1; }
    size_t dl = 0; int dst = 0;
    int rc = daemon_http(c, "GET", "/api/state", NULL, 0, dresp, MAX_STATE + 1024, &dl, &dst);
    if (rc != 0 || dst != 200) { LOGE("cannot read the daemon state (rc=%d http=%d)", rc, dst); return 3; }
    if (dl > MAX_STATE) { LOGE("daemon state is %zu bytes, more than the %u byte limit", dl, MAX_STATE); return 3; }
    rt_t rt; memset(&rt, 0, sizeof rt); rt.dhcp_c = rt.inet_c = -1;
    netinfo_t ni; net_collect(c, &rt, &ni);
    if (build_state(c, &rt, &ni, dresp, dl, &out, &t1, &t2) != 0) { LOGE("daemon state is not a JSON object"); return 3; }
    fwrite(out.p, 1, out.n, stdout); fputc('\n', stdout);
    return 0;
}

static void on_sig(int sig) { (void)sig; g_stop = 1; }

static void usage(const char *a)
{
    fprintf(stderr, "usage: %s [-c /etc/poultry/agent.conf] [-1] [-S] [-v]\n  -1  run one cycle and exit\n  -S  print the daemon state with net{} and board.agent filled in, then exit\n  -v  verbose\n", a);
}

int main(int argc, char **argv)
{
    const char *cf = "/etc/poultry/agent.conf";
    int once = 0, show_state = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-c") && i + 1 < argc) cf = argv[++i];
        else if (!strcmp(argv[i], "-1")) once = 1;
        else if (!strcmp(argv[i], "-S")) show_state = 1;
        else if (!strcmp(argv[i], "-v")) g_verbose = 1;
        else { usage(argv[0]); return 2; }
    }
    conf_t c;
    if (conf_load(&c, cf) != 0) return 1;
    if (show_state) return print_state_once(&c);

    struct sigaction sa; memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sig; sigaction(SIGTERM, &sa, NULL); sigaction(SIGINT, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    static state_t st;
    state_load(&c, &st);
    rt_t rt; memset(&rt, 0, sizeof rt); rt.started = time(NULL);

    buf_t req, app, evb;
    b_init(&req, MAX_BODY); b_init(&app, 16 * 1024); b_init(&evb, MAX_BODY);
    char *dresp = (char *)malloc(MAX_DAEMON_RESP), *cresp = (char *)malloc(MAX_CLOUD_RESP);
    if (!req.p || !app.p || !evb.p || !dresp || !cresp) { LOGE("out of memory"); return 1; }
    LOGI("started v%s, device=%s, daemon=%s:%d, interval=%ds", AGENT_VERSION, c.device_id, c.daemon_host, c.daemon_port, c.sync_interval);

    int rc = 0;
    while (!g_stop) {
        long long t0 = mono_ms();
        int again = 0;
        rc = cycle(&c, &st, &rt, &req, &app, &evb, dresp, cresp, &again);
        if (once) break;
        int wait_s;
        if (rc != 0) {                       /* offline: exponential backoff, capped; the daemon keeps controlling */
            wait_s = c.sync_interval;
            for (int i = 1; i < rt.fail_streak && wait_s < c.max_backoff; i++) wait_s *= 2;
            if (wait_s > c.max_backoff) wait_s = c.max_backoff;
            LOGW("sync failed (%d in a row); retry in %d s; nothing is lost, the daemon keeps the events", rt.fail_streak, wait_s);
        } else if (again) wait_s = 0;
        else {
            long long el = (mono_ms() - t0) / 1000;
            wait_s = (int)(c.sync_interval - el); if (wait_s < 1) wait_s = 1;
        }
        for (int i = 0; i < wait_s && !g_stop; i++) sleep(1);
    }
    if (st.dirty) state_save(&c, &st);
    LOGI("stopped");
    return once ? (rc == 0 ? 0 : 3) : 0;
}

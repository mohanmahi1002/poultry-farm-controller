/*
 * http_server.c - poultryd HTTP/1.1 API server (Task 6.2)
 *
 * Single thread, plain BSD sockets, no libraries. Called from the engine tick
 * loop through http_service(), which never blocks and does at most
 * HTTP_SERVICE_BUDGET_MS of work per call.
 *
 * Hard limits: header 4 KB, body 16 KB, 8 connections, 5 s per connection.
 * Connection: close is always sent. A client that stalls is dropped when its
 * 5 s budget is used up; until then it only costs one connection slot.
 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "http_server.h"
#include "http_util.h"
#include "daemon_api.h"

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
#define OUT_MAX              65536
#define EVENTS_DEF           50
#define EVENTS_CAP           200

/* ---- ENGINE ADAPTER ----------------------------------------------------- */
/* The only place that knows the 6.1 names. See tests/stub/daemon_api.h.      */
#define ENG_STATUS(b, n)            daemon_get_status_json((b), (n))
#define ENG_HEALTH(b, n)            daemon_get_health_json((b), (n))
#define ENG_SETTINGS(b, n)          daemon_get_settings_json((b), (n))
#define ENG_EVENTS(s, m, b, n)      daemon_get_events_json((s), (m), (b), (n))
#define ENG_PUT_SETTINGS(j, e, n)   daemon_put_settings_json((j), (e), (n))
#define ENG_SUBMIT(c, e, n)         daemon_submit_cmd((c), (e), (n))
/* ------------------------------------------------------------------------- */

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

static int        g_lfd = -1;
static http_cfg_t g_cfg;
static int        g_token_on;
static conn_t     g_conn[MAX_CONN];
static char       g_body[OUT_MAX];      /* scratch for engine JSON            */
static unsigned   g_rr;                 /* round robin start                  */
static unsigned long g_drops;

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

/* ---- config ------------------------------------------------------------- */

void http_cfg_defaults(http_cfg_t *cfg)
{
    memset(cfg, 0, sizeof *cfg);
    snprintf(cfg->bind, sizeof cfg->bind, "127.0.0.1");
    cfg->port = 8080;
}

int http_cfg_load(const char *path, http_cfg_t *cfg)
{
    FILE *f = fopen(path, "rb");
    char *buf;
    size_t n;
    double num;
    int b, rc = 0;

    http_cfg_defaults(cfg);
    if (!f)
        return -1;
    buf = malloc(65536);
    if (!buf) { fclose(f); return -1; }
    n = fread(buf, 1, 65535, f);
    buf[n] = '\0';
    fclose(f);

    if (!http_json_validate(buf)) {
        free(buf);
        return -1;
    }
    {
        char bind_tmp[HTTP_BIND_MAX];
        int r = http_json_get_str(buf, "bind", bind_tmp, sizeof bind_tmp);
        if (r == 1)
            memcpy(cfg->bind, bind_tmp, sizeof cfg->bind);
        else if (r < 0)
            rc = -1;                    /* wrong type or too long: keep default */
    }
    if (http_json_get_num(buf, "port", &num) == 1 && num >= 1 && num <= 65535)
        cfg->port = (int)num;
    else if (http_json_get_num(buf, "port", &num) == -1)
        rc = -1;
    {
        int r = http_json_get_str(buf, "token", cfg->token, sizeof cfg->token);
        if (r < 0) {
            cfg->token[0] = '\0';
            rc = -1;
        }
    }
    if (http_json_get_bool(buf, "trust_loopback", &b) == 1)
        cfg->trust_loopback = b;
    free(buf);
    return rc;
}

/* ---- start / stop ------------------------------------------------------- */

int http_start(const http_cfg_t *cfg)
{
    struct sockaddr_in sa;
    int one = 1;
    unsigned i;

    http_stop();
    g_cfg = *cfg;
    g_token_on = (g_cfg.token[0] != '\0' && strcmp(g_cfg.token, "TODO_USER") != 0);
    for (i = 0; i < MAX_CONN; i++)
        g_conn[i].fd = -1;

    g_lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (g_lfd < 0) {
        hlog("socket: %s", strerror(errno));
        return -1;
    }
    (void)setsockopt(g_lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)g_cfg.port);
    if (inet_pton(AF_INET, g_cfg.bind, &sa.sin_addr) != 1) {
        hlog("bad bind address '%s'", g_cfg.bind);
        goto fail;
    }
    if (bind(g_lfd, (struct sockaddr *)&sa, sizeof sa) < 0) {
        hlog("bind %s:%d: %s", g_cfg.bind, g_cfg.port, strerror(errno));
        goto fail;
    }
    if (listen(g_lfd, 16) < 0 || set_nonblock(g_lfd) < 0) {
        hlog("listen: %s", strerror(errno));
        goto fail;
    }
    if (!g_token_on && !g_cfg.trust_loopback)
        hlog("WARNING: no token and trust_loopback=false: all /api calls except "
             "/api/health will answer 401");
    if (!g_cfg.trust_loopback && strncmp(g_cfg.bind, "127.", 4) != 0)
        hlog("WARNING: listening on %s (not loopback); token required", g_cfg.bind);
    hlog("listening on %s:%d", g_cfg.bind, g_cfg.port);
    return 0;
fail:
    close(g_lfd);
    g_lfd = -1;
    return -1;
}

void http_stop(void)
{
    unsigned i;
    for (i = 0; i < MAX_CONN; i++)
        if (g_conn[i].fd >= 0 || g_conn[i].state != C_FREE)
            conn_close(&g_conn[i]);
    if (g_lfd >= 0) {
        close(g_lfd);
        g_lfd = -1;
    }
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

static void respond_err(conn_t *c, int code, const char *msg, const char *extra)
{
    char esc[256], body[320];
    int n;

    http_json_escape(esc, sizeof esc, msg);
    n = snprintf(body, sizeof body, "{\"ok\":false,\"error\":\"%s\"}", esc);
    /* if the body is not fully read, leftovers must be drained before close */
    if (!c->hdr_done || c->len < c->hdr_len + c->body_len)
        c->drain = 1;
    queue_response(c, code, body, (size_t)n, extra);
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
            if (strlen(line) >= sizeof c->method) goto bad;
            snprintf(c->method, sizeof c->method, "%s", line);
            q = strchr(sp1, '?');
            if (q) {
                *q++ = '\0';
                if (strlen(q) >= sizeof c->query) {
                    respond_err(c, 400, "query string too long", NULL);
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
                    respond_err(c, 413, "body too large (max 16384 bytes)", NULL);
                    return -1;
                }
                c->body_len = (size_t)cl;
            } else if (ieq(line, "transfer-encoding")) {
                respond_err(c, 400, "Transfer-Encoding not supported", NULL);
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
    respond_err(c, 400, "malformed request", NULL);
    return -1;
}

/* ---- authentication ----------------------------------------------------- */

/* Returns 1 and sets *src when allowed, 0 when 401. See API.md "Authentication". */
static int authorize(const conn_t *c, daemon_src_t *src)
{
    if (g_token_on && c->have_token) {
        if (http_ct_equal(c->token, g_cfg.token)) {
            *src = SRC_CLOUD;               /* the cloud agent */
            return 1;
        }
        return 0;                           /* wrong token: never falls back */
    }
    if (c->loopback && g_cfg.trust_loopback) {
        *src = SRC_LOCAL;
        return 1;
    }
    return 0;
}

/* ---- handlers ----------------------------------------------------------- */

static void send_engine_json(conn_t *c, int n)
{
    if (n < 0 || (size_t)n >= sizeof g_body) {
        respond_err(c, 500, "engine error", NULL);
        return;
    }
    respond_ok_json(c, g_body, (size_t)n);
}

static void h_command(conn_t *c, const char *body, daemon_src_t src)
{
    daemon_cmd_t cmd;
    char err[96] = "";
    char tmp[96];
    char resp[160];
    double num;
    int b, r, n;

    if (!http_json_validate(body)) {
        respond_err(c, 400, "invalid JSON (expected one object)", NULL);
        return;
    }
    memset(&cmd, 0, sizeof cmd);
    cmd.src = src;          /* from authentication only; body "source" ignored */

    r = http_json_get_str(body, "cmd", cmd.cmd, sizeof cmd.cmd);
    if (r == 0) { respond_err(c, 400, "missing required field: cmd", NULL); return; }
    if (r < 0 || cmd.cmd[0] == '\0') {
        respond_err(c, 400, "field cmd must be a non-empty string (max 23 chars)", NULL);
        return;
    }
    r = http_json_get_str(body, "channel", cmd.channel, sizeof cmd.channel);
    if (r < 0) { respond_err(c, 400, "field channel must be a string (max 31 chars)", NULL); return; }
    r = http_json_get_str(body, "reason", cmd.reason, sizeof cmd.reason);
    if (r < 0) { respond_err(c, 400, "field reason must be a string (max 63 chars)", NULL); return; }

    r = http_json_get_num(body, "value", &num);
    if (r == 1) {
        cmd.value = num;
        cmd.has_value = 1;
    } else if (r < 0) {
        r = http_json_get_bool(body, "value", &b);
        if (r == 1) {
            cmd.value = b ? 1.0 : 0.0;
            cmd.has_value = 1;
        } else {
            respond_err(c, 400, "field value must be a number or boolean", NULL);
            return;
        }
    }
    (void)tmp;

    r = ENG_SUBMIT(&cmd, err, sizeof err);
    switch (r) {
    case DAEMON_OK:
        n = snprintf(resp, sizeof resp, "{\"ok\":true,\"source\":\"%s\"}",
                     src == SRC_LOCAL ? "local" : "cloud");
        queue_response(c, 200, resp, (size_t)n, NULL);
        break;
    case DAEMON_ERR_INVALID:
        respond_err(c, 400, err[0] ? err : "command rejected: invalid", NULL);
        break;
    case DAEMON_ERR_PRECEDENCE:
        respond_err(c, 409, err[0] ? err : "rejected by source precedence", NULL);
        break;
    case DAEMON_ERR_QUEUE_FULL:
        respond_err(c, 503, err[0] ? err : "command queue full", "Retry-After: 1\r\n");
        break;
    default:
        respond_err(c, 500, err[0] ? err : "engine error", NULL);
        break;
    }
}

static void h_settings_put(conn_t *c, const char *body)
{
    char err[160] = "";
    int r;

    if (!http_json_validate(body)) {
        respond_err(c, 400, "invalid JSON (expected one object)", NULL);
        return;
    }
    r = ENG_PUT_SETTINGS(body, err, sizeof err);
    if (r == DAEMON_OK)
        queue_response(c, 200, "{\"ok\":true}", 11, NULL);
    else if (r == DAEMON_ERR_INVALID)
        respond_err(c, 422, err[0] ? err : "invalid settings", NULL);
    else if (r == DAEMON_ERR_QUEUE_FULL)
        respond_err(c, 503, err[0] ? err : "busy", "Retry-After: 1\r\n");
    else
        respond_err(c, 500, err[0] ? err : "engine error", NULL);
}

static void h_events(conn_t *c)
{
    long since, max;
    int n;

    if (http_query_long(c->query, "since", 0, &since) < 0 || since < 0 ||
        since > 4294967295L) {
        respond_err(c, 400, "since must be an integer >= 0", NULL);
        return;
    }
    if (http_query_long(c->query, "max", EVENTS_DEF, &max) < 0 || max < 1) {
        respond_err(c, 400, "max must be an integer >= 1", NULL);
        return;
    }
    if (max > EVENTS_CAP)
        max = EVENTS_CAP;
    n = ENG_EVENTS((uint32_t)since, (int)max, g_body, sizeof g_body);
    send_engine_json(c, n);
}

static void dispatch(conn_t *c)
{
    const char *body = c->in + c->hdr_len;
    const char *allow;
    daemon_src_t src = SRC_LOCAL;
    int is_get, is_put, is_post;

    c->in[c->hdr_len + c->body_len] = '\0';
    is_get  = strcmp(c->method, "GET") == 0;
    is_put  = strcmp(c->method, "PUT") == 0;
    is_post = strcmp(c->method, "POST") == 0;

    if (strcmp(c->path, "/api/health") == 0) {
        if (!is_get) { respond_err(c, 405, "method not allowed", "Allow: GET\r\n"); return; }
        send_engine_json(c, ENG_HEALTH(g_body, sizeof g_body));
        return;
    }

    if (strcmp(c->path, "/api/status") == 0 || strcmp(c->path, "/api/events") == 0)
        allow = "Allow: GET\r\n";
    else if (strcmp(c->path, "/api/settings") == 0)
        allow = "Allow: GET, PUT\r\n";
    else if (strcmp(c->path, "/api/command") == 0)
        allow = "Allow: POST\r\n";
    else {
        respond_err(c, 404, "not found", NULL);
        return;
    }

    if (!authorize(c, &src)) {
        respond_err(c, 401, "unauthorized", NULL);
        return;
    }

    if (strcmp(c->path, "/api/status") == 0) {
        if (!is_get) goto m405;
        send_engine_json(c, ENG_STATUS(g_body, sizeof g_body));
    } else if (strcmp(c->path, "/api/events") == 0) {
        if (!is_get) goto m405;
        h_events(c);
    } else if (strcmp(c->path, "/api/settings") == 0) {
        if (is_get)
            send_engine_json(c, ENG_SETTINGS(g_body, sizeof g_body));
        else if (is_put)
            h_settings_put(c, body);
        else
            goto m405;
    } else {
        if (!is_post) goto m405;
        h_command(c, body, src);
    }
    return;
m405:
    respond_err(c, 405, "method not allowed", allow);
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
                    respond_err(c, 431, "request header too large (max 4096 bytes)", NULL);
                    return;
                }
                continue;
            }
            if (end > HDR_MAX) {
                respond_err(c, 431, "request header too large (max 4096 bytes)", NULL);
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
            static const char busy[] =
                "HTTP/1.1 503 Service Unavailable\r\n"
                "Content-Type: application/json\r\n"
                "Content-Length: 38\r\n"
                "Retry-After: 1\r\n"
                "Connection: close\r\n\r\n"
                "{\"ok\":false,\"error\":\"too many clients\"}";
            (void)send(fd, busy, sizeof busy - 1, MSG_DONTWAIT | MSG_NOSIGNAL);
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

void http_service(void)
{
    uint64_t start;
    unsigned k;

    if (g_lfd < 0)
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

/*
 * http_server.h - poultryd HTTP/1.1 API server (Task 6.2)
 *
 * Single threaded, polled from the engine tick loop. No libraries.
 */
#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

#include <stddef.h>

#define HTTP_BIND_MAX   64
#define HTTP_TOKEN_MAX  128

typedef struct {
    char bind[HTTP_BIND_MAX];     /* default "127.0.0.1"                       */
    int  port;                    /* default 8080 (ASSUMPTION)                 */
    char token[HTTP_TOKEN_MAX];   /* shared token; "" or "TODO_USER" = unset   */
    int  trust_loopback;          /* 1: loopback without token is SRC_LOCAL    */
} http_cfg_t;

void http_cfg_defaults(http_cfg_t *cfg);

/* Fill cfg from the top level keys of daemon.json: bind, port, token,
 * trust_loopback. Unknown keys are ignored. Returns 0, or -1 on read/parse
 * error (cfg is left with defaults + whatever parsed before the error). */
int  http_cfg_load(const char *path, http_cfg_t *cfg);

/* Open the listening socket (non-blocking). 0 on success, -1 on error. */
int  http_start(const http_cfg_t *cfg);

/* Poll once: accept, read, answer, drop stalled clients.
 * Never blocks; returns within HTTP_SERVICE_BUDGET_MS (30 ms) of work,
 * well under the 50 ms the engine allows. Safe to call before http_start
 * (does nothing). */
void http_service(void);

/* Close all sockets. */
void http_stop(void);

#endif

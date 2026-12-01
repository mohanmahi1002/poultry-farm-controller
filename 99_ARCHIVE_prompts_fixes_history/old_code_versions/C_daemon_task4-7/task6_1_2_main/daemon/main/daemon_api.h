#ifndef DAEMON_API_H
#define DAEMON_API_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "daemon_types.h"
typedef struct daemon daemon_t;                    /* opaque, owned by main.c */
typedef enum { CMD_SET_MODE = 0, CMD_SET_OUTPUT = 1, CMD_CLEAR_OVERRIDES = 2, CMD_ACK_ALARMS = 3 } cmd_type_t;
typedef struct {
	cmd_type_t type; cmd_source_t source;
	run_mode_t mode;                               /* CMD_SET_MODE */
	out_kind_t out; uint8_t index; bool on;        /* CMD_SET_OUTPUT (index = fan number 0.., else 0) */
	uint32_t duration_s;                           /* 0 = default expiry (never "forever") */
} daemon_cmd_t;
#define DAEMON_OK 0
#define DAEMON_ERR_BADARG   (-1)
#define DAEMON_ERR_REJECTED (-2)                   /* lower source than active command */
#define DAEMON_ERR_FULL     (-3)                   /* queue full */
#define DAEMON_ERR_SETTINGS (-4)                   /* settings invalid, see err text */
#define DAEMON_ERR_BUSY     (-5)
int daemon_status_json(daemon_t *d, char *buf, size_t n);
int daemon_settings_json(daemon_t *d, char *buf, size_t n);
int daemon_events_json(daemon_t *d, uint64_t since_seq, int max, char *buf, size_t n);
int daemon_health_json(daemon_t *d, char *buf, size_t n);
int daemon_put_settings(daemon_t *d, const char *json, size_t len, cmd_source_t src, char *err, size_t en);
int daemon_submit_command(daemon_t *d, const daemon_cmd_t *c, char *err, size_t en);
typedef struct http_server http_server_t;
http_server_t *http_start(daemon_t *d, const char *bind_addr, int port, char *err, size_t en);
int  http_fd(const http_server_t *h);              /* -1 if none */
void http_service(http_server_t *h);               /* non-blocking, < 50 ms */
void http_stop(http_server_t *h);
#endif

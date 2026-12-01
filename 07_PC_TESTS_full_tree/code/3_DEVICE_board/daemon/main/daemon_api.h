#ifndef DAEMON_API_H
#define DAEMON_API_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "daemon_types.h"
typedef struct daemon daemon_t;                    /* opaque, owned by main.c */
typedef enum { CMD_SET_MODE = 0, CMD_SET_OUTPUT = 1, CMD_CLEAR_OVERRIDES = 2, CMD_ACK_ALARMS = 3,
	CMD_CLEAR_OUTPUT = 4, CMD_MUTE_ALARMS = 5, CMD_SYNC_CLOCK = 6,
	CMD_FEED_START = 7, CMD_FEED_STOP = 8, CMD_FEED_RESET = 9,
	CMD_GEN_START = 10, CMD_POWER_RESET = 11, CMD_SET_FEEDER = 12 } cmd_type_t;   /* Fix 5g-4: GEN_START = generator TEST RUN for duration_s (0 = 600 s, capped like manual commands), no transfer; POWER_RESET = clear ATS FAULT / GEN_LOCKOUT. There is NO gen_stop (owner question 7) */   /* Fix 5g-3: duration_s of FEED_STOP = hold time (0 = default, capped like manual commands) */  /* CLEAR_OUTPUT: one output back to AUTO (Fix 4); MUTE_ALARMS: silence the buzzer (Fix 5g-1) */
typedef struct {
	cmd_type_t type; cmd_source_t source;
	run_mode_t mode;                               /* CMD_SET_MODE */
	out_kind_t out; uint8_t index; bool on;        /* CMD_SET_OUTPUT (index = fan number 0.., else 0) */
	uint32_t duration_s;                           /* 0 = default expiry (never "forever") */
	uint8_t feeder_index;                          /* CMD_SET_FEEDER: 0..4 = main, lines 1..4 */
	uint32_t mute_min;                             /* Fix 5g-1: MUTE_ALARMS (or ACK_ALARMS with mute): buzzer re-sounds after N min if a CRITICAL is still unacked; 0 = until the next new alarm */
	int64_t epoch;                                 /* Fix 5g-2: CMD_SYNC_CLOCK: new UTC time in seconds (2025-01-01 .. 2099-12-31) */
	bool mute;                                     /* Fix 5g-1: ACK_ALARMS only: also mute (POST /api/ack with mute_min) */
	uint32_t alarm_mask;                           /* Fix 5g-5: ACK_ALARMS only: 0 = all alarms, else exactly ONE bit = that alarm (bit = alarm_bit_from_name()) */
	uint32_t tag;                                  /* 0 = not tracked; else a handle for daemon_command_result() (Fix 4) */
} daemon_cmd_t;
#define DAEMON_OK 0
#define SYNC_EPOCH_MIN 1735689600LL                /* 2025-01-01 UTC, same as the HAL clock default min_epoch */
#define SYNC_EPOCH_MAX 4102444799LL                /* 2099-12-31 UTC (DS3231 holds years 2000..2099) */
#define DAEMON_ERR_BADARG   (-1)
#define DAEMON_ERR_REJECTED (-2)                   /* lower source than active command */
#define DAEMON_ERR_FULL     (-3)                   /* queue full */
#define DAEMON_ERR_SETTINGS (-4)                   /* settings invalid, see err text */
#define DAEMON_ERR_BUSY     (-5)
#define DAEMON_ERR_STALE    (-6)                   /* settings base_version is old: the HTTP layer answers 409 (Fix 3) */
/* Fix 5g-5: alarm id (the names in the state's alarms[] list, e.g. "sensor_lost") -> bit 0.., or -1 if unknown. Implemented in status.c. */
int alarm_bit_from_name(const char *name);
int daemon_status_json(daemon_t *d, char *buf, size_t n);
int daemon_settings_json(daemon_t *d, char *buf, size_t n);
int daemon_events_json(daemon_t *d, uint64_t since_seq, int max, char *buf, size_t n);
int daemon_health_json(daemon_t *d, char *buf, size_t n);
int daemon_put_settings(daemon_t *d, const char *json, size_t len, cmd_source_t src, char *err, size_t en);
int daemon_submit_command(daemon_t *d, const daemon_cmd_t *c, char *err, size_t en);
/* What happened to a command that was submitted with tag != 0 (Fix 4, for GET /api/command/<id>). */
#define DAEMON_CMD_UNKNOWN (-1)                    /* never seen, or forgotten (result ring of 32 overwritten) */
#define DAEMON_CMD_PENDING  0                      /* queued, the next tick has not run it yet */
#define DAEMON_CMD_APPLIED  1                      /* *applied_utc = engine time of the tick that applied it */
#define DAEMON_CMD_DROPPED  2                      /* refused at apply time (a higher source got in first, table full) */
int daemon_command_result(daemon_t *d, uint32_t tag, int64_t *applied_utc);
#define HTTP_TOKEN_MAX 128
/* Who may call the HTTP API (Fix 4). Each token is bound to ONE source (shared contract C). "" or "TODO_USER" = unset.
 * token_cloud -> ONLINE_WEB, token_hmi -> UART_HMI, token_eth -> ETH_CTRL. trust_loopback: a loopback caller WITHOUT a
 * token is accepted as LOCAL_AUTO. A wrong token is always 401. All tokens that are set must differ. */
typedef struct { char token_cloud[HTTP_TOKEN_MAX], token_hmi[HTTP_TOKEN_MAX], token_eth[HTTP_TOKEN_MAX]; bool trust_loopback; } http_auth_t;
typedef struct http_server http_server_t;
http_server_t *http_start(daemon_t *d, const char *bind_addr, int port, char *err, size_t en);
int  http_set_auth(http_server_t *h, const http_auth_t *a, char *err, size_t en);   /* 0 ok; <0 = refused (duplicate tokens) */
int  http_fd(const http_server_t *h);              /* -1 if none */
void http_service(http_server_t *h);               /* non-blocking, < 50 ms */
void http_stop(http_server_t *h);
#endif

#ifndef DAEMON_TYPES_H
#define DAEMON_TYPES_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef enum {
	SRC_LOCAL_AUTO = 0, SRC_ONLINE_WEB = 1, SRC_UART_HMI = 2, SRC_ETH_CTRL = 3
} cmd_source_t;
/* Source compatibility for historical unit tests and old persisted data readers.
 * New production code must use the four contract names above. */
#define SRC_AUTO SRC_LOCAL_AUTO
#define SRC_SCHEDULE SRC_LOCAL_AUTO
#define SRC_CLOUD SRC_ONLINE_WEB
#define SRC_LOCAL SRC_UART_HMI
typedef enum { MODE_AUTO = 0, MODE_MANUAL = 1 } run_mode_t;
typedef enum { OUT_FAN = 0, OUT_PAD = 1, OUT_HEATER = 2, OUT_LIGHT = 3 } out_kind_t;
typedef struct {
	uint64_t seq; int64_t utc; uint8_t level;   /* 0 info, 1 warn, 2 alarm, 3 error */
	char code[24]; char text[120];
} daemon_event_t;
#endif

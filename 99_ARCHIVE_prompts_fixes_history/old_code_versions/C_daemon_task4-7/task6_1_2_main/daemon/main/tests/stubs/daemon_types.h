#ifndef DAEMON_TYPES_H
#define DAEMON_TYPES_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef enum { SRC_AUTO = 0, SRC_SCHEDULE = 1, SRC_CLOUD = 2, SRC_LOCAL = 3 } cmd_source_t;
typedef enum { MODE_AUTO = 0, MODE_MANUAL = 1 } run_mode_t;
typedef enum { OUT_FAN = 0, OUT_PAD = 1, OUT_HEATER = 2, OUT_LIGHT = 3 } out_kind_t;
typedef struct {
	uint64_t seq; int64_t utc; uint8_t level;   /* 0 info, 1 warn, 2 alarm, 3 error */
	char code[24]; char text[120];
} daemon_event_t;
#endif

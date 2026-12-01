#ifndef FEED_WIRE_H
#define FEED_WIRE_H
/* Fix 5d: connects modules/feed.c (silo motor M1 + distribution motor M4 sequencer) to the engine.
 * - inputs (logical true = active, polarity belongs to active_low in io_map.json): hopper_high, hopper_low, eol_pan, feed_overload
 * - outputs: feed_m1, feed_m4 (normal outputs, safe level OFF: a failed write / shutdown / crash turns the motors OFF)
 * - Feed control is ON only when all 6 channels exist in io_map.json. None = OFF (status says feed.enabled:false). 1-5 = startup refused.
 * - The feed never runs while the site is on the generator or while the ATS is switching / restarting loads (see pw_feed_blocked).
 * Pure tick style like the module: no I/O in here. */
#include <stdbool.h>
#include <stdint.h>
#include "feed.h"

#define FW_MAX_SCHEDULE 6
typedef struct { uint16_t minute_of_day; uint32_t duration_s; } fw_schedule_t;

#define FW_ALM_FEED_FAIL   (1u << 9)    /* alarm bits above the 6 core bits and the 3 power bits */
#define FW_ALM_FEED_SENSOR (1u << 10)

enum { FW_BAD_HH = 1, FW_BAD_HL = 2, FW_BAD_PAN = 4, FW_BAD_OVL = 8 };   /* failed input reads (bit mask) */

typedef struct {
	bool hopper_high, hopper_low, pan_full, overload;   /* last read values (a failed read is reported in `bad`) */
	uint8_t bad;                                         /* FW_BAD_* */
	bool temp_valid; int16_t temp_dC;                    /* control temperature */
	int16_t block_dC;                                    /* feeding is blocked at/above this temperature (the core critical temperature) */
	bool time_valid; uint16_t minute_of_day;
	bool gen_active;                                     /* pw_feed_blocked() */
	bool reset;                                          /* edge: clear the feed ALARM (command comes with Fix 5g) */
} fw_in_t;

typedef enum { FW_EV_NONE = 0, FW_EV_START, FW_EV_STOP, FW_EV_END, FW_EV_RETRY, FW_EV_ALARM, FW_EV_RESET, FW_EV_BLOCK, FW_EV_SENSOR } fw_ev_type_t;
typedef struct { fw_ev_type_t type; uint8_t arg; } fw_event_t;   /* arg: FW_EV_STOP = feed_stop_t, FW_EV_BLOCK / FW_EV_SENSOR = new mask */
#define FW_MAX_EVENTS 6

typedef struct {
	bool enabled;
	feed_cfg_t cfg; feed_node_state_t st; feed_out_t out;
	fw_in_t in;                                          /* the inputs of the last tick */
	/* Fix 5g-3 operator commands. Hold = feed_stop: block bit "manual" until hold_until_ms (monotonic, so a clock jump does not change it). */
	bool req_start, req_reset, hold; uint32_t hold_until_ms;
	fw_schedule_t schedule[FW_MAX_SCHEDULE]; uint8_t schedule_count;
	int32_t schedule_last_day[FW_MAX_SCHEDULE];
	bool req_schedule; uint32_t req_schedule_s; bool schedule_active; uint32_t schedule_end_ms;
	int start_result; const char *start_why;             /* FW_START_*; why a start request was refused */
	feed_state_t prev_state; uint8_t prev_blocks, prev_sf;
	int64_t last_start_utc;                              /* 0 = none since boot (counters are not persisted: the storage layer is frozen) */
	const char *last_stop;                               /* "none" | "hopper_high" | "pan_full" | "window_closed" | "blocked" */
	fw_event_t ev[FW_MAX_EVENTS]; uint8_t n_ev;          /* events of the last fw_tick */
} feed_wire_t;

#define FW_START_NONE 0       /* no request this tick */
#define FW_START_OK 1
#define FW_START_REFUSED 2
void fw_init(feed_wire_t *w, bool enabled);
void fw_request_start(feed_wire_t *w);                              /* clears an operator hold, then asks for ONE start attempt in the next fw_tick */
void fw_request_stop(feed_wire_t *w, uint32_t now_ms, uint32_t hold_s);   /* motors OFF in the next fw_tick, no start for hold_s seconds (0 = 1 s) */
void fw_request_reset(feed_wire_t *w);
void fw_set_schedule(feed_wire_t *w, const fw_schedule_t *entries, uint8_t count);
void fw_request_scheduled(feed_wire_t *w, uint32_t duration_s);                              /* clears the feed ALARM (edge) */
void fw_tick(feed_wire_t *w, uint32_t now_ms, int64_t utc, const fw_in_t *in);
uint32_t fw_alarm_bits(const feed_wire_t *w);
const char *fw_state_name(feed_state_t s);
const char *fw_stop_name(feed_stop_t r);
/* comma list of the names of a mask, e.g. "gen,heat"; "" if none. Writes at most n bytes. */
void fw_blocks_text(uint8_t m, char *o, size_t n);
void fw_sensor_text(uint8_t m, char *o, size_t n);
#endif

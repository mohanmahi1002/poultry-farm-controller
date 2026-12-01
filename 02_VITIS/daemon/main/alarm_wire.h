#ifndef ALARM_WIRE_H
#define ALARM_WIRE_H
/* Fix 5b: connects the core's alarm flags (CORE_ALM_*, "state, not delivery") to modules/alarms.c, which does the delivery:
 * delay, de-duplication, acknowledge, mute, buzzer pattern, alarm relay. Channel index = core alarm bit (0..5). */
#include "alarms.h"
#include "core.h"
#define AW_CHANNELS 11  /* 0..5 core alarms, 6..8 power (Fix 5c: gen_start_fail, ats_fault, grid_fail), 9..10 feed (Fix 5d: feed_fail, feed_sensor) */
typedef struct { alarm_cfg_t cfg; alarm_state_t st; alarm_out_t out; } alarm_wire_t;
void aw_init(alarm_wire_t *w);
/* One call per engine tick. core_alarms = out.alarms of this tick. ack/mute are one-shot requests. */
void aw_tick(alarm_wire_t *w, uint32_t now_ms, uint32_t core_alarms, bool ack, bool mute, uint16_t ack_mask);   /* ack_mask (Fix 5g-5): single alarms to acknowledge in this tick (bit = alarm) */
bool aw_level_critical(unsigned channel);
#endif

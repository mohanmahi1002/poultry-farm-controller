#include <string.h>
#include "alarm_wire.h"

/* DECISIONS (owner may change; see FIX_PROGRESS.md Fix 5b):
 *  CRITICAL: critical_heat, sensor_lost, bad_settings.   WARNING: fan_fail_suspect, sump_low, heater_hw_fault.
 *  No extra delay: the core already debounces its flags. Auto-clear (not latching): an alarm that is gone disappears.
 *  Buzzer pattern 1 s on / 1 s off (critical), 1 s on / 5 s off (warning): the engine ticks once per second, so a pattern
 *  shorter than 1 s could not be shown. The alarm relay follows CRITICAL alarms only; ack and mute do not change it. */
static const alarm_level_t LEVEL[AW_CHANNELS] = { LEVEL_CRITICAL, LEVEL_CRITICAL, LEVEL_WARNING, LEVEL_WARNING, LEVEL_WARNING, LEVEL_CRITICAL,
	LEVEL_CRITICAL, LEVEL_CRITICAL, LEVEL_WARNING,   /* Fix 5c: gen_start_fail, ats_fault CRITICAL; grid_fail WARNING (the power is out but the generator carries the load) */
	LEVEL_WARNING, LEVEL_WARNING };                   /* Fix 5d: feed_fail (2 failed cycles, motors off), feed_sensor (hopper / end-pan sensor fault): birds are not in danger within minutes */

bool aw_level_critical(unsigned ch) { return ch < AW_CHANNELS && LEVEL[ch] == LEVEL_CRITICAL; }

void aw_init(alarm_wire_t *w)
{
	memset(w, 0, sizeof *w);
	w->cfg.n = AW_CHANNELS;
	for (unsigned i = 0; i < AW_CHANNELS; i++) {
		alarm_chan_cfg_t *c = &w->cfg.ch[i];
		c->enabled = true; c->level = LEVEL[i]; c->kind = ALARM_KIND_DIGITAL;
		c->trip = 0.5f; c->clear = 0.5f; c->delay_on_ms = 0; c->delay_off_ms = 0; c->latching = false;
		c->fault_on_invalid = false; c->dedup_group = 0;
	}
	w->cfg.ch[10].delay_on_ms = 10000;   /* Fix 5d: feed_sensor must persist 10 s (a hopper sensor may flicker); the others stay undelayed */
	w->cfg.crit_on_ms = 1000; w->cfg.crit_off_ms = 1000; w->cfg.warn_on_ms = 1000; w->cfg.warn_off_ms = 5000;
	w->cfg.mute_timeout_ms = 0; w->cfg.relay_on_warning = false;
	alarms_init(&w->st);
}

void aw_tick(alarm_wire_t *w, uint32_t now_ms, uint32_t core_alarms, bool ack, bool mute, uint16_t ack_mask)
{
	alarm_in_t in;
	memset(&in, 0, sizeof in);
	in.now_ms = now_ms; in.ack_cmd = ack; in.mute_cmd = mute; in.ack_mask = ack_mask;
	for (unsigned i = 0; i < AW_CHANNELS; i++) { in.s[i].value = (core_alarms >> i) & 1u ? 1.0f : 0.0f; in.s[i].valid = true; }
	alarms_tick(&w->cfg, &w->st, &in, &w->out);
}

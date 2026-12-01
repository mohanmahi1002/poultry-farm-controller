#include <stdio.h>
#include <string.h>
#include "feed_wire.h"

/* DECISIONS (owner may change; see FIX_PROGRESS.md Fix 5d). None of these numbers came from the owner (open question 8):
 *  - motor order and timing: M4 (distribution) first, M1 (silo auger) after 5 s; M1 stops first, M4 runs on 10 s (3 s when the end pan is full)
 *  - a cycle may run at most 10 min, then it counts as failed; one retry after 60 s; the second failure latches the ALARM
 *  - each motor must be OFF 10 s before a start; at most 12 starts per hour
 *  - no schedule window (feeds whenever the hopper is LOW), so the clock is not needed (allow_without_time)
 *  - feeding is blocked at the core CRITICAL temperature (+ 2.0 C hysteresis), on the generator, during a source change
 *  - a lost control temperature does NOT block feeding (the birds still have to eat); no run-feedback input exists in contract B
 *  - one overload input (FEED_OVERLOAD) is used for both motors. A failed read of it counts as "tripped". */
static void defaults(feed_cfg_t *c)
{
	memset(c, 0, sizeof *c);
	c->downstream_lead_ms = 5000; c->run_on_ms = 10000; c->pan_full_run_on_ms = 3000;
	c->max_run_ms = 600000; c->retry_pause_ms = 60000; c->min_off_ms = 10000; c->max_starts_per_hour = 12;
	c->n_windows = 0; c->allow_without_time = true;
	c->heat_enabled = true; c->heat_block_c = 99.0f; c->heat_hyst_c = 2.0f; c->temp_invalid_blocks = false;
	c->use_run_fb = false; c->run_fb_confirm_ms = 0; c->pan_stuck_ms = 0;
}
void fw_init(feed_wire_t *w, bool enabled)
{
	memset(w, 0, sizeof *w);
	w->enabled = enabled; defaults(&w->cfg); feed_init(&w->st);
	w->prev_state = FEED_IDLE; w->last_stop = "none";
}
static void push(feed_wire_t *w, fw_ev_type_t t, uint8_t arg)
{
	if (w->n_ev < FW_MAX_EVENTS) { w->ev[w->n_ev].type = t; w->ev[w->n_ev].arg = arg; w->n_ev++; }
}
void fw_request_start(feed_wire_t *w) { w->req_start = true; w->hold = false; w->hold_until_ms = 0; }
void fw_request_stop(feed_wire_t *w, uint32_t now_ms, uint32_t hold_s)
{
	w->req_start = false; w->hold = true;
	w->hold_until_ms = now_ms + (hold_s ? hold_s : 1u) * 1000u;      /* hold_s <= manual_max_s (a day at most): no overflow */
}
void fw_request_reset(feed_wire_t *w) { w->req_reset = true; }
void fw_set_schedule(feed_wire_t *w, const fw_schedule_t *entries, uint8_t count)
{
	if (!w) return;
	if (count > FW_MAX_SCHEDULE) count = FW_MAX_SCHEDULE;
	memset(w->schedule, 0, sizeof w->schedule);
	if (entries && count) memcpy(w->schedule, entries, count * sizeof entries[0]);
	w->schedule_count = count;
}
void fw_request_scheduled(feed_wire_t *w, uint32_t duration_s)
{
	if (!w || duration_s == 0 || duration_s > 3600) return;
	w->req_schedule = true; w->req_schedule_s = duration_s;
}
static bool moving(feed_state_t s) { return s == FEED_START_M4 || s == FEED_RUN || s == FEED_RUNON; }

void fw_tick(feed_wire_t *w, uint32_t now_ms, int64_t utc, const fw_in_t *in)
{
	feed_in_t f; feed_state_t from = w->prev_state;
	w->n_ev = 0; w->in = *in; w->start_result = FW_START_NONE; w->start_why = "";
	if (!w->enabled) { w->req_start = w->req_reset = false; return; }
	memset(&f, 0, sizeof f);
	f.now_ms = now_ms;
	f.hopper_high = in->hopper_high; f.hopper_low = in->hopper_low;
	f.hopper_valid = !(in->bad & (FW_BAD_HH | FW_BAD_HL));
	f.pan_full = in->pan_full; f.pan_valid = !(in->bad & FW_BAD_PAN);
	f.gen_active = in->gen_active;
	f.temp_c = in->temp_dC / 10.0f; f.temp_valid = in->temp_valid;
	f.minute_of_day = in->minute_of_day; f.time_valid = in->time_valid;
	f.m1_fault = f.m4_fault = in->overload || (in->bad & FW_BAD_OVL);   /* unreadable overload input = tripped (fail safe) */
	f.reset_cmd = in->reset || w->req_reset; w->req_reset = false;
	if (w->schedule_active && (int32_t)(now_ms - w->schedule_end_ms) >= 0) { f.schedule_end = true; w->schedule_active = false; }
	if (w->req_schedule) f.start_req = true;
	if (w->hold && (int32_t)(now_ms - w->hold_until_ms) >= 0) w->hold = false;   /* hold over: automatic feeding resumes */
	f.hold = w->hold;
	if (w->req_start && !in->hopper_high) f.start_req = true;                    /* a full hopper needs no feed */
	w->cfg.heat_block_c = in->block_dC / 10.0f;
	feed_tick(&w->cfg, &w->st, &f, &w->out);
	if (w->req_start) {                                  /* ONE attempt: never a delayed start after the reason has gone */
		char bt[40];
		w->req_start = false;
		if (w->out.state == FEED_START_M4 && from == FEED_IDLE) w->start_result = FW_START_OK;
		else {
			w->start_result = FW_START_REFUSED;
			fw_blocks_text(w->out.blocks, bt, sizeof bt);
			if (w->out.blocks) { static char why[64]; snprintf(why, sizeof why, "blocked by: %s", bt); w->start_why = why; }
			else if (w->out.state == FEED_ALARM) w->start_why = "feed alarm active: reset_feed first";
			else if (w->out.state == FEED_RETRY_WAIT) w->start_why = "waiting to retry a failed cycle";
			else if (moving(from)) w->start_why = "a cycle is already running";
			else if (in->hopper_high) w->start_why = "hopper is full";
			else if (in->pan_full) w->start_why = "end-of-line pan is full";
			else if (!w->out.in_window) w->start_why = "outside the feeding window";
			else w->start_why = "start gate: motors must be off 10 s, or too many starts this hour";
		}
	}
	if (w->req_schedule) {
		if (w->out.state == FEED_START_M4 && from == FEED_IDLE) {
			w->schedule_active = true;
			w->schedule_end_ms = now_ms + w->req_schedule_s * 1000u;
		}
		w->req_schedule = false; w->req_schedule_s = 0;
	}

	if (w->out.state != from) {
		const feed_state_t to = w->out.state;
		if (to == FEED_START_M4) { w->last_start_utc = utc; push(w, FW_EV_START, (uint8_t)(w->st.fails + 1)); }
		else if (to == FEED_RUNON) { w->last_stop = fw_stop_name(w->st.stop_reason); push(w, FW_EV_STOP, (uint8_t)w->st.stop_reason); }
		else if (to == FEED_IDLE && from == FEED_RUNON) push(w, FW_EV_END, 0);
		else if (to == FEED_IDLE && moving(from)) {
			if (w->out.blocks & FEED_BLK_MANUAL) { w->last_stop = "manual"; push(w, FW_EV_STOP, 0xFE); }   /* feed_stop */
			else { w->last_stop = "blocked"; push(w, FW_EV_STOP, 0xFF); }
		}
		else if (to == FEED_RETRY_WAIT) push(w, FW_EV_RETRY, w->st.fails);
		else if (to == FEED_ALARM) push(w, FW_EV_ALARM, 0);
		else if (to == FEED_IDLE && from == FEED_ALARM) push(w, FW_EV_RESET, 0);
		w->prev_state = to;
	}
	if (w->out.blocks != w->prev_blocks) { push(w, FW_EV_BLOCK, w->out.blocks); w->prev_blocks = w->out.blocks; }
	if ((w->out.sensor_fault & (FEED_SF_HOPPER | FEED_SF_PAN)) != w->prev_sf) {
		w->prev_sf = (uint8_t)(w->out.sensor_fault & (FEED_SF_HOPPER | FEED_SF_PAN)); push(w, FW_EV_SENSOR, w->prev_sf);
	}
}
uint32_t fw_alarm_bits(const feed_wire_t *w)
{
	uint32_t b = 0;
	if (!w->enabled) return 0;
	if (w->out.alarm_feed_fail) b |= FW_ALM_FEED_FAIL;
	if (w->out.sensor_fault & (FEED_SF_HOPPER | FEED_SF_PAN)) b |= FW_ALM_FEED_SENSOR;
	return b;
}
const char *fw_state_name(feed_state_t s)
{
	static const char *const n[] = { "IDLE", "START_M4", "RUN", "RUNON", "RETRY_WAIT", "ALARM" };
	return (unsigned)s < sizeof n / sizeof n[0] ? n[s] : "UNKNOWN";
}
const char *fw_stop_name(feed_stop_t r)
{
	return r == STOP_HOPPER ? "hopper_high" : r == STOP_PAN ? "pan_full" : r == STOP_WINDOW ? "window_closed" : "none";
}
static void list(uint8_t m, const char *const *names, unsigned nn, char *o, size_t n)
{
	size_t l = 0;
	if (!n) return;
	o[0] = 0;
	for (unsigned i = 0; i < nn; i++)
		if (m & (1u << i)) { int k = snprintf(o + l, n - l, "%s%s", l ? "," : "", names[i]); if (k < 0 || (size_t)k >= n - l) return; l += (size_t)k; }
}
void fw_blocks_text(uint8_t m, char *o, size_t n) { static const char *const t[] = { "gen", "heat", "sensor", "time", "manual" }; list(m, t, 5, o, n); }
void fw_sensor_text(uint8_t m, char *o, size_t n) { static const char *const t[] = { "hopper", "pan", "temp", "time", "pan_stuck" }; list(m, t, 5, o, n); }

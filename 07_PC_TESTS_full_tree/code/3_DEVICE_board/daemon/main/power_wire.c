#include <stdio.h>
#include <string.h>
#include "power_wire.h"

/* DECISIONS (owner may change; see FIX_PROGRESS.md Fix 5c). Times are what a generator-backed broiler shed normally needs;
 * none of them came from the owner. */
static void defaults(power_cfg_t *c)
{
	memset(c, 0, sizeof *c);
	c->grid_fail_debounce_ms = 10000;   /* grid must be bad 10 s before the generator is asked to start */
	c->gen_start_timeout_ms = 30000; c->gen_retry_pause_ms = 10000; c->gen_max_attempts = 3;
	c->gen_stabilise_ms = 30000;        /* generator voltage must stay OK 30 s before the load is moved */
	c->gen_loss_debounce_ms = 5000;
	c->bbm_ms = 3000;                   /* dead time with both contactors open */
	c->contactor_timeout_ms = 5000; c->contactor_travel_ms = 1000;   /* travel is used because there is no aux feedback */
	c->grid_return_debounce_ms = 60000; c->gen_cooldown_ms = 120000;
	c->lockout_auto_retry_ms = 300000;  /* after 3 failed starts try again every 5 min (there is no reset command before Fix 5g) */
	c->use_feedback = false;
	c->n_loads = PW_LOADS; c->load_settle_ms = 5000; c->load_stagger_ms = 3000;
	c->gen_load_mask = 0xFF;            /* all loads may run on the generator: owner to confirm (open question 7) */
}
void pw_init(power_wire_t *w, bool enabled)
{
	memset(w, 0, sizeof *w);
	w->enabled = enabled; defaults(&w->cfg);
	w->grid_ok = true; w->gen_ok = false;           /* used only until the first successful input read */
	power_init(&w->st); w->st.init = false; w->prev_state = ATS_GRID;
}

int pw_boot_sync(power_wire_t *w, uint32_t now_ms, bool grid_ok, bool gen_ok, bool eb, bool gen, bool gen_start)
{
	power_state_t *s = &w->st;
	const uint32_t travel = w->cfg.contactor_travel_ms;
	w->grid_ok = grid_ok; w->gen_ok = gen_ok;
	if (!eb && !gen) { w->prev_gen_start = gen_start; return 0; }   /* power_tick() starts normally (waits bbm before the first close) */
	power_init(s); s->init = true;
	s->state_since = now_ms; s->grid_prev = grid_ok; s->grid_edge = now_ms; s->gen_prev = gen_ok; s->gen_edge = now_ms;
	s->eb_cmd_since = s->gen_cmd_since = now_ms;
	w->prev_gen_start = gen_start;
	if (eb && gen) {                                  /* paralleled: the module opens both and latches FAULT */
		s->eb_cmd = s->gen_cmd = true; s->fault = ATS_FAULT_INTERLOCK; s->state = ATS_FAULT; w->prev_state = ATS_FAULT; return 3;
	}
	/* The OTHER contactor was read open and is physically not closed, so its dead time is already served: do not make the filter
	 * in power_interlock_filter() open the contactor that is carrying the load just because "boot counts as just opened". */
	if (gen) {                                        /* resume on the generator: do NOT touch the closed GEN contactor */
		s->eb_cmd_since = now_ms - w->cfg.bbm_ms;
		s->gen_cmd = true; s->gen_cmd_since = now_ms - travel; s->gen_start_cmd = true; s->target = 1;
		s->state = ATS_ON_GEN; w->prev_state = ATS_ON_GEN; return 2;
	}
	s->gen_cmd_since = now_ms - w->cfg.bbm_ms;
	s->eb_cmd = true; s->eb_cmd_since = now_ms - travel;   /* EB closed: normal GRID state, already confirmed closed */
	s->state = ATS_GRID; w->prev_state = ATS_GRID; return 1;
}

static bool switching(ats_state_t s)
{
	return s == ATS_OPEN_EB || s == ATS_OPEN_GEN || s == ATS_BREAK || s == ATS_CLOSE_GEN || s == ATS_CLOSE_EB || s == ATS_FAULT;
}
static uint8_t all_loads(const power_cfg_t *c) { return (uint8_t)((c->n_loads >= 8 ? 0xFFu : (1u << c->n_loads) - 1u)); }

void pw_tick(power_wire_t *w, uint32_t now_ms, int64_t utc, bool reset)
{
	power_in_t in;
	w->changed = false;
	if (!w->enabled) return;
	memset(&in, 0, sizeof in);
	/* Fix 5g-4: a test run ends when its time is up, or as soon as the ATS leaves plain grid operation (a real grid failure takes over:
	 * the module asks for the generator by itself, and the test must not come back later when the grid returns). */
	if (w->manual_run && (ms_reached(now_ms, w->manual_since_ms, w->manual_dur_ms) ||
	    (w->st.state != ATS_GRID && w->st.state != ATS_GRID_FAIL_DEBOUNCE))) w->manual_run = false;
	in.now_ms = now_ms; in.grid_ok = w->grid_ok; in.gen_ok = w->gen_ok; in.reset_cmd = reset || w->reset_pending; in.manual_start = w->manual_run;
	w->reset_pending = false;
	power_tick(&w->cfg, &w->st, &in, &w->out);
	w->changed = w->out.state != w->prev_state;
	if (w->changed) {
		if (w->out.state == ATS_ON_GEN || w->out.state == ATS_COOLDOWN) w->last_transfer_utc = utc;   /* a transfer just completed */
		w->prev_state = w->out.state;
	}
	/* staggered restart: starts when a source change begins, ends when every allowed load is back on the new source */
	if (switching(w->out.state)) w->gate = true;
	else if (w->gate) {
		uint8_t want = w->out.on_gen ? (uint8_t)(w->cfg.gen_load_mask & all_loads(&w->cfg)) : all_loads(&w->cfg);
		if ((w->out.on_grid || w->out.on_gen) && (w->out.load_mask & want) == want) w->gate = false;
	}
}

void pw_gate(const power_wire_t *w, core_outputs_t *o, uint8_t fan_count)
{
	/* In the tick the ATS enters a switching state the module still reports the OLD source (the contactor opens one tick later):
	 * the loads are dropped from that tick on, so the fans are off BEFORE a contactor moves. */
	uint8_t m;
	if (!w->enabled || !w->gate) return;
	m = switching(w->out.state) ? 0 : w->out.load_mask;
	for (unsigned i = 0; i < fan_count && i < CORE_MAX_FANS; i++)
		if (!((m >> (i % PW_LOADS)) & 1u)) o->fan[i] = false;
	o->pad_pump = false; o->heater = false; o->light = false;   /* fans first: the rest only after all loads are back */
}

uint32_t pw_alarm_bits(const power_wire_t *w)
{
	uint32_t b = 0;
	if (!w->enabled) return 0;
	if (w->out.alarm_gen_start_fail) b |= PW_ALM_GEN_START_FAIL;
	if (w->out.alarm_fault) b |= PW_ALM_ATS_FAULT;
	if (!w->grid_ok && w->out.state != ATS_GRID && w->out.state != ATS_GRID_FAIL_DEBOUNCE) b |= PW_ALM_GRID_FAIL;
	return b;
}

/* Fix 5g-4 -------------------------------------------------------------------------------------------------------------- */
static void why(power_wire_t *w, const char *fmt, const char *a) { snprintf(w->why, sizeof w->why, fmt, a); }
int pw_request_start(power_wire_t *w, uint32_t now_ms, uint32_t dur_s)
{
	const ats_state_t s = w->st.state;
	w->why[0] = '\0';
	if (!w->enabled) { why(w, "%s", "power control is not installed"); return 1; }
	if (s == ATS_FAULT || s == ATS_GEN_LOCKOUT) { why(w, "ATS is in %s: reset_power first", pw_state_name(s)); return 1; }
	if (s != ATS_GRID && s != ATS_GRID_FAIL_DEBOUNCE) { why(w, "ATS is busy (%s): the generator is already handled by the ATS", pw_state_name(s)); return 1; }
	if (dur_s == 0) dur_s = 1;
	if (dur_s > 86400u) dur_s = 86400u;
	w->manual_run = true; w->manual_since_ms = now_ms; w->manual_dur_ms = dur_s * 1000u;   /* a second request replaces the first (last wins) */
	return 0;
}
int pw_request_reset(power_wire_t *w)
{
	const ats_state_t s = w->st.state;
	w->why[0] = '\0';
	if (!w->enabled) { why(w, "%s", "power control is not installed"); return 1; }
	if (s != ATS_FAULT && s != ATS_GEN_LOCKOUT) { why(w, "nothing to reset: ATS is in %s", pw_state_name(s)); return 1; }
	w->reset_pending = true;
	return 0;
}
uint32_t pw_manual_left_s(const power_wire_t *w, uint32_t now_ms)
{
	uint32_t el;
	if (!w->enabled || !w->manual_run) return 0;
	el = ms_elapsed(now_ms, w->manual_since_ms);
	return el >= w->manual_dur_ms ? 0 : (w->manual_dur_ms - el + 999u) / 1000u;
}

bool pw_feed_blocked(const power_wire_t *w) { return w->enabled && (w->out.state != ATS_GRID || w->gate); }

static const char *const STATE[] = { "GRID", "GRID_FAIL_DEBOUNCE", "GEN_START", "GEN_RETRY_WAIT", "GEN_STABILISE", "OPEN_EB", "OPEN_GEN",
	"BREAK", "CLOSE_GEN", "CLOSE_EB", "ON_GEN", "GRID_RETURN_DEBOUNCE", "COOLDOWN", "GEN_LOCKOUT", "FAULT" };
const char *pw_state_name(ats_state_t s) { return (unsigned)s < sizeof STATE / sizeof STATE[0] ? STATE[s] : "UNKNOWN"; }
const char *pw_fault_name(ats_fault_t f)
{
	static const char *const n[] = { "none", "eb_did_not_open", "gen_did_not_open", "eb_did_not_close", "gen_did_not_close", "interlock" };
	return (unsigned)f < sizeof n / sizeof n[0] ? n[f] : "unknown";
}
const char *pw_source_name(const power_wire_t *w) { return w->out.on_grid ? "EB" : w->out.on_gen ? "GEN" : "NONE"; }

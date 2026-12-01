#include "core.h"
#include <string.h>

#define LONG_AGO 3000000000u
static uint32_t el(uint32_t now, uint32_t t) { return (uint32_t)(now - t); }

void core_settings_default(core_settings_t *s)
{
	memset(s, 0, sizeof *s);
	s->fan_count = 4; s->fan_mode = CORE_FAN_TEMP; s->target_dC = 250;
	s->critical_dC = 380; s->critical_hyst_dC = 20;
	s->cycle_on_ms = 60000; s->cycle_off_ms = 240000; s->cycle_stagger_ms = 5000;
	s->cycle_hot_above_dC = 30; s->cycle_hot_hyst_dC = 10;
	s->temp_step_dC = 10; s->temp_hyst_dC = 5;
	s->temp_min_on_ms = 30000; s->temp_min_off_ms = 30000; s->temp_start_delay_ms = 10000;
	s->temp_rotate = true;
	s->rh_high_dPct = 700; s->rh_hyst_dPct = 50; s->rh_target_shift_dC = 20;
	s->sensor_lost_ms = 60000; s->sensor_recover_ms = 10000; s->fb_on_ms = 180000; s->fb_off_ms = 120000;
	s->ff_enable = true; s->ff_window_ms = 600000; s->ff_rise_dC = 5;
	s->pad_hot_above_dC = 30; s->pad_hot_hyst_dC = 10;
	s->pad_dry_rh_on_dPct = 400; s->pad_dry_rh_off_dPct = 500; s->pad_dry_min_temp_dC = 200;
	s->pad_min_fans = 1; s->pad_airflow_delay_ms = 5000; s->sump_debounce_ms = 3000;
	s->heater_on_below_dC = 50; s->heater_off_below_dC = 20;
	s->heater_min_on_ms = 10000; s->heater_min_off_ms = 10000; s->heater_max_fans = 1;
}

int core_settings_validate(const core_settings_t *s)
{
	const uint32_t MAXMS = 604800000u; /* 7 days */
	if (!s) return CORE_ERR_SETTINGS;
	if (s->fan_count < 1 || s->fan_count > CORE_MAX_FANS) return CORE_ERR_SETTINGS;
	if (s->fan_mode != CORE_FAN_CYCLE && s->fan_mode != CORE_FAN_TEMP) return CORE_ERR_SETTINGS;
	if (s->critical_dC <= s->target_dC || s->critical_hyst_dC < 0) return CORE_ERR_SETTINGS;
	if (s->cycle_on_ms == 0 || s->cycle_on_ms > MAXMS || s->cycle_off_ms > MAXMS) return CORE_ERR_SETTINGS;
	if (s->cycle_stagger_ms > MAXMS || s->cycle_hot_fans > s->fan_count) return CORE_ERR_SETTINGS;
	if (s->cycle_hot_hyst_dC < 0 || s->cycle_hot_above_dC <= 0) return CORE_ERR_SETTINGS;
	if (s->temp_step_dC <= 0 || s->temp_hyst_dC < 0) return CORE_ERR_SETTINGS;
	if (s->sensor_lost_ms == 0 || s->fb_on_ms == 0 || s->fb_on_ms > MAXMS || s->fb_off_ms > MAXMS) return CORE_ERR_SETTINGS;
	if (s->ff_enable && (s->ff_window_ms == 0 || s->ff_rise_dC <= 0)) return CORE_ERR_SETTINGS;
	if (s->pad_min_fans > s->fan_count || s->pad_hot_hyst_dC < 0) return CORE_ERR_SETTINGS;
	if (s->pad_dry_enable && s->pad_dry_rh_off_dPct <= s->pad_dry_rh_on_dPct) return CORE_ERR_SETTINGS;
	if (s->heater_off_below_dC >= s->heater_on_below_dC) return CORE_ERR_SETTINGS;
	if (s->light_count > CORE_MAX_LIGHT_WIN) return CORE_ERR_SETTINGS;
	for (unsigned i = 0; i < s->light_count; i++)
		if (s->light[i].on_min > 1439 || s->light[i].off_min > 1439) return CORE_ERR_SETTINGS;
	if (s->use_age_curve) {
		if (s->curve_count > CORE_MAX_CURVE) return CORE_ERR_SETTINGS;
		for (unsigned i = 1; i < s->curve_count; i++)
			if (s->curve[i].age_days <= s->curve[i - 1].age_days) return CORE_ERR_SETTINGS;
	}
	return CORE_OK;
}

void core_state_init(core_state_t *st) { memset(st, 0, sizeof *st); }

static int16_t target_for(const core_settings_t *s, uint16_t age)
{
	const core_curve_pt_t *c = s->curve; unsigned n = s->curve_count;
	if (!s->use_age_curve || n == 0) return s->target_dC;
	if (age <= c[0].age_days) return c[0].target_dC;
	if (age >= c[n - 1].age_days) return c[n - 1].target_dC;
	for (unsigned i = 1; i < n; i++)
		if (age <= c[i].age_days) {
			int32_t a0 = c[i - 1].age_days, a1 = c[i].age_days, t0 = c[i - 1].target_dC, t1 = c[i].target_dC;
			return (int16_t)(t0 + ((t1 - t0) * ((int32_t)age - a0)) / (a1 - a0));
		}
	return c[n - 1].target_dC;
}

static void cyc_restart(core_cycle_t *c) { c->set = false; }
static void cyc_eval(core_cycle_t *c, uint32_t on, uint32_t off, uint32_t stag, uint8_t cnt, uint32_t now, bool *res)
{
	if (!c->set || c->on != on || c->off != off || c->stag != stag || c->cnt != cnt) { /* restart on X/Y change */
		c->set = true; c->on = on; c->off = off; c->stag = stag; c->cnt = cnt; c->t0 = now;
	}
	uint32_t e = el(now, c->t0);
	for (unsigned i = 0; i < cnt; i++) {
		uint32_t d = (uint32_t)i * stag;
		if (e < d) { res[i] = false; continue; }           /* staggered start: not yet started */
		uint32_t p = e - d;
		if (off == 0) res[i] = on > 0;
		else if (on == 0) res[i] = false;
		else res[i] = (p % (on + off)) < on;                 /* every fan starts in ON */
	}
}

static void set_fan(core_state_t *st, unsigned i, bool v, uint32_t now)
{
	if (st->fan_on[i] != v) { st->fan_on[i] = v; st->fan_chg[i] = now; }
}
static uint8_t count_on(const core_state_t *st, unsigned n)
{
	uint8_t k = 0; for (unsigned i = 0; i < n; i++) if (st->fan_on[i]) k++; return k;
}
static void apply(core_state_t *st, const bool *res, unsigned n, uint32_t now)
{
	for (unsigned i = 0; i < CORE_MAX_FANS; i++) set_fan(st, i, i < n ? res[i] : false, now);
}
static void reset_normal(core_state_t *st, const core_settings_t *s, uint32_t now)
{
	cyc_restart(&st->cyc); st->hot = false;
	st->stage = count_on(st, s->fan_count); st->stage_chg = now; st->rot_chg = now;
}

static void fans_cycle(core_state_t *st, const core_settings_t *s, int16_t T, int16_t tgt, uint32_t now)
{
	bool res[CORE_MAX_FANS] = {0}; unsigned n = s->fan_count;
	cyc_eval(&st->cyc, s->cycle_on_ms, s->cycle_off_ms, s->cycle_stagger_ms, n, now, res);
	if (!st->hot && T >= tgt + s->cycle_hot_above_dC) st->hot = true;
	else if (st->hot && T <= tgt + s->cycle_hot_above_dC - s->cycle_hot_hyst_dC) {
		st->hot = false; cyc_restart(&st->cyc); /* back to cycle: restart in ON */
		cyc_eval(&st->cyc, s->cycle_on_ms, s->cycle_off_ms, s->cycle_stagger_ms, n, now, res);
	}
	if (st->hot) {
		unsigned k = s->cycle_hot_fans ? s->cycle_hot_fans : n;
		for (unsigned i = 0; i < k; i++) res[i] = true;
	}
	apply(st, res, n, now);
}

static void fans_temp(core_state_t *st, const core_settings_t *s, int16_t T, int16_t tgt, uint32_t now)
{
	unsigned n = s->fan_count;
	if (st->stage < n && T >= tgt + (int)st->stage * s->temp_step_dC && el(now, st->stage_chg) >= s->temp_start_delay_ms) {
		st->stage++; st->stage_chg = now;
	} else if (st->stage > 0 && T < tgt + ((int)st->stage - 1) * s->temp_step_dC - s->temp_hyst_dC) {
		st->stage--;
		if (st->stage == 0 && s->temp_rotate) st->rot = (uint8_t)((st->rot + 1) % n);
	}
	if (st->stage == 0 || st->stage >= n) st->rot_chg = now;
	else if (s->temp_rotate_ms && el(now, st->rot_chg) >= s->temp_rotate_ms) {
		st->rot = (uint8_t)((st->rot + 1) % n); st->rot_chg = now;
	}
	for (unsigned i = 0; i < n; i++) {
		unsigned j = (i + n - st->rot) % n;
		bool want = j < st->stage;
		if (want != st->fan_on[i]) {
			uint32_t need = st->fan_on[i] ? s->temp_min_on_ms : s->temp_min_off_ms;
			if (el(now, st->fan_chg[i]) >= need) set_fan(st, i, want, now);
		}
	}
}

static void init_state(core_state_t *st, const core_settings_t *s, const core_inputs_t *in, uint32_t now)
{
	memset(st, 0, sizeof *st);
	st->initialized = true; st->phase = CORE_PHASE_NORMAL; st->mode_applied = s->fan_mode;
	st->prev_valid = in->temp_valid; st->valid_since = now; st->invalid_since = now;
	st->last_temp = in->temp_valid ? in->temp_dC : s->target_dC;
	for (unsigned i = 0; i < CORE_MAX_FANS; i++) st->fan_chg[i] = now - LONG_AGO;
	st->stage_chg = now - LONG_AGO; st->rot_chg = now;
	st->sump_raw = st->sump_db = in->sump_ok; st->sump_chg = now;
	st->heater_chg = now - LONG_AGO;
}

static void failsafe(core_outputs_t *out)
{
	memset(out, 0, sizeof *out);
	for (unsigned i = 0; i < CORE_MAX_FANS; i++) out->fan[i] = true; /* ventilate; everything else off */
	out->fans_on = CORE_MAX_FANS; out->alarms = CORE_ALM_BAD_SETTINGS;
}

int core_tick(const core_settings_t *s, const core_inputs_t *in, core_state_t *st, core_outputs_t *out, uint32_t now)
{
	if (!s || !in || !st || !out) return CORE_ERR_ARG;
	if (core_settings_validate(s) != CORE_OK) { failsafe(out); st->initialized = false; return CORE_ERR_SETTINGS; }
	if (!st->initialized) init_state(st, s, in, now);
	const unsigned n = s->fan_count;

	/* 2. sensor tracking */
	bool tv = in->temp_valid;
	if (tv) { st->last_temp = in->temp_dC; if (!st->prev_valid) st->valid_since = now; }
	else if (st->prev_valid) st->invalid_since = now;
	st->prev_valid = tv;
	if (!tv) { if (!st->lost && el(now, st->invalid_since) >= s->sensor_lost_ms) st->lost = true; }
	else if (st->lost && el(now, st->valid_since) >= s->sensor_recover_ms) st->lost = false;
	const int16_t T = st->last_temp;

	/* 3. effective target */
	int16_t tgt = target_for(s, in->age_days), eff = tgt;
	if (s->fan_mode == CORE_FAN_TEMP && s->rh_enable && in->rh_valid) {
		if (!st->rh_active && in->rh_dPct >= s->rh_high_dPct) st->rh_active = true;
		else if (st->rh_active && in->rh_dPct <= s->rh_high_dPct - s->rh_hyst_dPct) st->rh_active = false;
	}
	if (s->fan_mode == CORE_FAN_TEMP && s->rh_enable && st->rh_active) eff = (int16_t)(tgt - s->rh_target_shift_dC);

	/* 4. phase */
	if (st->lost) st->crit = false;
	else if (!st->crit && T >= s->critical_dC) st->crit = true;
	else if (st->crit && T <= s->critical_dC - s->critical_hyst_dC) st->crit = false;
	core_phase_t ph = st->lost ? CORE_PHASE_SENSOR_LOST : (st->crit ? CORE_PHASE_CRITICAL : CORE_PHASE_NORMAL);
	if (ph != st->phase) {
		if (ph == CORE_PHASE_SENSOR_LOST) cyc_restart(&st->fb);
		if (ph == CORE_PHASE_NORMAL) reset_normal(st, s, now);
		st->phase = ph;
	}
	if (st->mode_applied != s->fan_mode) { st->mode_applied = s->fan_mode; reset_normal(st, s, now); }

	/* 5. fans */
	if (ph == CORE_PHASE_CRITICAL) {
		bool res[CORE_MAX_FANS]; for (unsigned i = 0; i < CORE_MAX_FANS; i++) res[i] = true;
		apply(st, res, n, now);
	} else if (ph == CORE_PHASE_SENSOR_LOST) {
		bool res[CORE_MAX_FANS] = {0};
		cyc_eval(&st->fb, s->fb_on_ms, s->fb_off_ms, s->cycle_stagger_ms, (uint8_t)n, now, res);
		apply(st, res, n, now);
	} else if (s->fan_mode == CORE_FAN_CYCLE) fans_cycle(st, s, T, tgt, now);
	else fans_temp(st, s, T, eff, now);
	uint8_t fans_on = count_on(st, n);

	/* 6. fan-failure suspicion */
	if (!s->ff_enable || ph == CORE_PHASE_SENSOR_LOST || fans_on == 0 || T < tgt) { st->ff_win = false; st->ff_alarm = false; }
	else if (!st->ff_win) { st->ff_win = true; st->ff_start = now; st->ff_ref = T; }
	else if (el(now, st->ff_start) >= s->ff_window_ms) {
		st->ff_alarm = (T >= st->ff_ref + s->ff_rise_dC);
		st->ff_start = now; st->ff_ref = T;
	}

	/* 7. cooling pad */
	if (in->sump_ok != st->sump_raw) { st->sump_raw = in->sump_ok; st->sump_chg = now; }
	if (el(now, st->sump_chg) >= s->sump_debounce_ms) st->sump_db = st->sump_raw;
	bool pad = false;
	if (s->pad_enable) {
		if (!st->pad_hot && T >= tgt + s->pad_hot_above_dC) st->pad_hot = true;
		else if (st->pad_hot && T <= tgt + s->pad_hot_above_dC - s->pad_hot_hyst_dC) st->pad_hot = false;
		bool dry_ok = s->pad_dry_enable && in->rh_valid;
		if (!dry_ok) st->pad_dry = false;
		else if (!st->pad_dry && in->rh_dPct <= s->pad_dry_rh_on_dPct && T >= s->pad_dry_min_temp_dC) st->pad_dry = true;
		else if (st->pad_dry && (in->rh_dPct >= s->pad_dry_rh_off_dPct || T < s->pad_dry_min_temp_dC)) st->pad_dry = false;
		uint8_t need = s->pad_min_fans ? s->pad_min_fans : 1;
		if (fans_on >= need) { if (!st->air_ok) { st->air_ok = true; st->air_since = now; } }
		else st->air_ok = false;
		bool airflow = st->air_ok && el(now, st->air_since) >= s->pad_airflow_delay_ms;
		bool forced = (ph == CORE_PHASE_CRITICAL);
		bool want = (st->pad_hot || st->pad_dry || forced) && st->sump_db && airflow && ph != CORE_PHASE_SENSOR_LOST;
		if (!want) { st->pulse_run = false; pad = false; }
		else if (s->pad_pulse_on_ms && s->pad_pulse_off_ms && !forced) {
			if (!st->pulse_run) { st->pulse_run = true; st->pulse_on = true; st->pulse_chg = now; }
			else if (st->pulse_on && el(now, st->pulse_chg) >= s->pad_pulse_on_ms) { st->pulse_on = false; st->pulse_chg = now; }
			else if (!st->pulse_on && el(now, st->pulse_chg) >= s->pad_pulse_off_ms) { st->pulse_on = true; st->pulse_chg = now; }
			pad = st->pulse_on;
		} else { st->pulse_run = false; pad = true; }
	} else { st->pad_hot = st->pad_dry = st->air_ok = st->pulse_run = false; }
	st->pad_on = pad;

	/* 8. heater */
	bool heat = st->heater_on;
	if (s->heater_enable) {
		bool block = !tv || ph != CORE_PHASE_NORMAL || !in->heater_hw_ok || pad || fans_on > s->heater_max_fans;
		if (block) heat = false;
		else if (heat) {
			bool done = T >= tgt - s->heater_off_below_dC;
			bool maxed = s->heater_max_on_ms && el(now, st->heater_chg) >= s->heater_max_on_ms;
			if ((done && el(now, st->heater_chg) >= s->heater_min_on_ms) || maxed) heat = false;
		} else if (T <= tgt - s->heater_on_below_dC && el(now, st->heater_chg) >= s->heater_min_off_ms) heat = true;
	} else heat = false;
	if (heat != st->heater_on) { st->heater_on = heat; st->heater_chg = now; }

	/* 9. lights */
	if (s->light_count == 0) st->light = false;
	else if (in->time_valid) {
		bool on = false; unsigned m = in->minute_of_day;
		for (unsigned i = 0; i < s->light_count; i++) {
			unsigned a = s->light[i].on_min, b = s->light[i].off_min;
			if (a == b) continue;
			if (a < b ? (m >= a && m < b) : (m >= a || m < b)) on = true;
		}
		st->light = on;
	} /* time invalid: hold last state */

	/* 10. outputs */
	memset(out, 0, sizeof *out);
	for (unsigned i = 0; i < n; i++) out->fan[i] = st->fan_on[i];
	out->fans_on = fans_on; out->pad_pump = pad; out->heater = heat; out->light = st->light;
	out->phase = ph; out->eff_target_dC = eff;
	if (ph == CORE_PHASE_CRITICAL) out->alarms |= CORE_ALM_CRITICAL_HEAT;
	if (ph == CORE_PHASE_SENSOR_LOST) out->alarms |= CORE_ALM_SENSOR_LOST;
	if (st->ff_alarm) out->alarms |= CORE_ALM_FAN_FAIL_SUSPECT;
	if (s->pad_enable && !st->sump_db) out->alarms |= CORE_ALM_SUMP_LOW;
	if (s->heater_enable && !in->heater_hw_ok) out->alarms |= CORE_ALM_HEATER_HW_FAULT;
	return CORE_OK;
}

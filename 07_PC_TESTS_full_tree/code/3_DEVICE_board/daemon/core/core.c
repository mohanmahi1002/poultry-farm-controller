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
	s->pad_hot_enable = true; s->pad_hot_above_dC = 30; s->pad_hot_hyst_dC = 10;
	s->pad_dry_rh_on_dPct = 400; s->pad_dry_rh_off_dPct = 500; s->pad_dry_min_temp_dC = 200;
	s->pad_min_fans = 1; s->pad_airflow_delay_ms = 5000; s->sump_debounce_ms = 3000;
	s->heater_on_below_dC = 50; s->heater_off_below_dC = 20;
	s->heater_min_on_ms = 10000; s->heater_min_off_ms = 10000; s->heater_max_fans = 1;
	/* per-fan block: ready to use (all installed, TEMP, AUTO) but OFF until use_fan_cfg is set */
	s->use_fan_cfg = false;
	for (unsigned i = 0; i < CORE_MAX_FANS; i++) { s->fan_cfg[i].installed = true; s->fan_cfg[i].role = CORE_FAN_TEMP; s->fan_cfg[i].ctl = CORE_CTL_AUTO; s->fan_cfg[i].group = 0; }
}

void core_settings_expand_fans(core_settings_t *s)
{
	if (!s) return;
	for (unsigned i = 0; i < CORE_MAX_FANS; i++) {
		s->fan_cfg[i].installed = i < s->fan_count; s->fan_cfg[i].role = s->fan_mode;
		s->fan_cfg[i].ctl = CORE_CTL_AUTO; s->fan_cfg[i].group = 0;
	}
	s->use_fan_cfg = true;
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
	if (s->pad_min_fans > s->fan_count || s->pad_hot_hyst_dC < 0 || s->pad_temp_limit_dC < 0 || s->pad_rh_block_dPct < 0 || s->pad_rh_block_dPct > 1000) return CORE_ERR_SETTINGS;
	if (s->pad_dry_enable && s->pad_dry_rh_off_dPct <= s->pad_dry_rh_on_dPct) return CORE_ERR_SETTINGS;
	if (s->heater_off_below_dC >= s->heater_on_below_dC) return CORE_ERR_SETTINGS;
	if (s->light_count > CORE_MAX_LIGHT_WIN) return CORE_ERR_SETTINGS;
	for (unsigned i = 0; i < s->light_count; i++)
		if (s->light[i].on_min > 1439 || s->light[i].off_min > 1439) return CORE_ERR_SETTINGS;
	if (s->light_prog_count > CORE_MAX_LIGHT_PROG) return CORE_ERR_SETTINGS;
	for (unsigned i = 0; i < s->light_prog_count; i++) {
		if (s->light_prog[i].on_min > 1439 || s->light_prog[i].off_min > 1439) return CORE_ERR_SETTINGS;
		if (i && s->light_prog[i].from_day < s->light_prog[i - 1].from_day) return CORE_ERR_SETTINGS; /* sorted */
	}
	if (s->use_fan_cfg) {
		unsigned inst = 0;
		for (unsigned i = 0; i < s->fan_count; i++) {
			const core_fan_cfg_t *c = &s->fan_cfg[i];
			if (c->role != CORE_FAN_CYCLE && c->role != CORE_FAN_TEMP) return CORE_ERR_SETTINGS;
			if (c->ctl != CORE_CTL_AUTO && c->ctl != CORE_CTL_MANUAL_ON && c->ctl != CORE_CTL_MANUAL_OFF) return CORE_ERR_SETTINGS;
			if (c->group > CORE_MAX_STAGE_GROUP) return CORE_ERR_SETTINGS;
			if (c->installed) inst++;
		}
		if (inst == 0) return CORE_ERR_SETTINGS;   /* a shed with no fan at all is a settings mistake: alarm, not silence */
	}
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

/* ------------------------------------------------------------------ fan plan ----
 * Built every tick from the settings (cheap, 16 slots). It answers: which slots exist, which are installed, which are
 * CYCLE or TEMP, which are held MANUAL, and how the TEMP+AUTO fans are grouped into stage "units". */
typedef struct {
	unsigned n;                           /* slots 0..n-1 are driven */
	bool inst[CORE_MAX_FANS], is_temp[CORE_MAX_FANS];
	core_fan_ctl_t ctl[CORE_MAX_FANS];
	unsigned ninst, ncyc, ntemp;          /* installed / installed CYCLE-role / installed TEMP-role */
	uint8_t inst_rank[CORE_MAX_FANS];     /* rank among installed fans            (stagger of the fallback pattern) */
	uint8_t cyc_rank[CORE_MAX_FANS];      /* rank among installed CYCLE-role fans (stagger of the cycle timer)      */
	uint8_t unit_of[CORE_MAX_FANS];       /* TEMP+AUTO fan -> stage unit, else 0xFF */
	unsigned nunits; uint8_t unit_first[CORE_MAX_FANS]; /* unit -> lowest slot in it */
	uint32_t sig;                         /* fingerprint of installed / role / group (not of the AUTO/MANUAL choice) */
} plan_t;

static void build_plan(const core_settings_t *s, plan_t *p)
{
	uint8_t grp_unit[CORE_MAX_STAGE_GROUP + 1];
	uint32_t h = 2166136261u;
	memset(p, 0, sizeof *p); memset(grp_unit, 0xFF, sizeof grp_unit);
	p->n = s->fan_count;
	h = (h ^ p->n) * 16777619u;
	for (unsigned i = 0; i < p->n; i++) {
		bool inst = true, temp = (s->fan_mode == CORE_FAN_TEMP); core_fan_ctl_t ctl = CORE_CTL_AUTO; uint8_t g = 0;
		if (s->use_fan_cfg) { const core_fan_cfg_t *c = &s->fan_cfg[i]; inst = c->installed; temp = (c->role == CORE_FAN_TEMP); ctl = c->ctl; g = c->group; }
		p->inst[i] = inst; p->is_temp[i] = temp; p->ctl[i] = ctl; p->unit_of[i] = 0xFF;
		h = (h ^ (uint32_t)(inst ? 1 : 0) ^ (uint32_t)(temp ? 2 : 0) ^ ((uint32_t)g << 2)) * 16777619u;
		if (!inst) continue;
		p->inst_rank[i] = (uint8_t)p->ninst++;
		if (temp) p->ntemp++; else p->cyc_rank[i] = (uint8_t)p->ncyc++;
		if (temp && ctl == CORE_CTL_AUTO) {
			if (g == 0 || grp_unit[g] == 0xFF) {            /* a new stage unit starts at this fan */
				p->unit_first[p->nunits] = (uint8_t)i; p->unit_of[i] = (uint8_t)p->nunits;
				if (g) grp_unit[g] = (uint8_t)p->nunits;
				p->nunits++;
			} else p->unit_of[i] = grp_unit[g];             /* joins the unit of its group */
		}
	}
	p->sig = h;
}

/* index of the unit that leads, given the saved lead SLOT: first unit whose lowest slot is >= lead, else unit 0 */
static unsigned lead_unit(const plan_t *p, uint8_t lead)
{
	for (unsigned u = 0; u < p->nunits; u++) if (p->unit_first[u] >= lead) return u;
	return 0;
}
static void rot_advance(core_state_t *st, const plan_t *p)
{
	if (p->nunits == 0) return;
	st->rot = p->unit_first[(lead_unit(p, st->rot) + 1) % p->nunits];
}

static void set_fan(core_state_t *st, unsigned i, bool v, uint32_t now)
{
	if (st->fan_on[i] != v) { st->fan_on[i] = v; st->fan_chg[i] = now; }
}
static uint8_t count_on(const core_state_t *st, unsigned n)
{
	uint8_t k = 0; for (unsigned i = 0; i < n; i++) if (st->fan_on[i]) k++; return k;
}
static unsigned units_on(const core_state_t *st, const plan_t *p)
{
	unsigned k = 0;
	for (unsigned u = 0; u < p->nunits; u++) {
		bool any = false;
		for (unsigned i = 0; i < p->n; i++) if (p->unit_of[i] == u && st->fan_on[i]) any = true;
		if (any) k++;
	}
	return k;
}

/* Write wanted values to the fans. Not installed -> OFF. MANUAL -> its hold. TEMP+AUTO fans only when with_temp
 * (CRITICAL and SENSOR_LOST decide them here; in NORMAL the TEMP engine decides them with min on/off times). */
static void apply(core_state_t *st, const plan_t *p, const bool *res, bool with_temp, uint32_t now)
{
	for (unsigned i = 0; i < CORE_MAX_FANS; i++) {
		bool v;
		if (i >= p->n || !p->inst[i]) v = false;
		else if (p->ctl[i] == CORE_CTL_MANUAL_ON) v = true;
		else if (p->ctl[i] == CORE_CTL_MANUAL_OFF) v = false;
		else if (p->is_temp[i] && !with_temp) continue;
		else v = res[i];
		set_fan(st, i, v, now);
	}
}
static void reset_normal(core_state_t *st, const plan_t *p, uint32_t now)
{
	cyc_restart(&st->cyc); st->hot = false;
	st->stage = (uint8_t)units_on(st, p); st->stage_chg = now; st->rot_chg = now;
}

static void fans_cycle(core_state_t *st, const core_settings_t *s, const plan_t *p, int16_t T, int16_t tgt, bool *res, uint32_t now)
{
	bool cres[CORE_MAX_FANS] = {0}; unsigned cnt = p->ncyc;
	if (cnt == 0) { cyc_restart(&st->cyc); st->hot = false; return; }
	cyc_eval(&st->cyc, s->cycle_on_ms, s->cycle_off_ms, s->cycle_stagger_ms, (uint8_t)cnt, now, cres);
	if (!st->hot && T >= tgt + s->cycle_hot_above_dC) st->hot = true;
	else if (st->hot && T <= tgt + s->cycle_hot_above_dC - s->cycle_hot_hyst_dC) {
		st->hot = false; cyc_restart(&st->cyc); /* back to cycle: restart in ON */
		cyc_eval(&st->cyc, s->cycle_on_ms, s->cycle_off_ms, s->cycle_stagger_ms, (uint8_t)cnt, now, cres);
	}
	unsigned forced = 0, k = s->cycle_hot_fans ? s->cycle_hot_fans : cnt;   /* hot override: CYCLE + AUTO fans only */
	for (unsigned i = 0; i < p->n; i++) {
		if (!p->inst[i] || p->is_temp[i] || p->ctl[i] != CORE_CTL_AUTO) continue;
		bool v = cres[p->cyc_rank[i]];
		if (st->hot && forced < k) { v = true; forced++; }
		res[i] = v;
	}
}

static void fans_temp(core_state_t *st, const core_settings_t *s, const plan_t *p, int16_t T, int16_t tgt, uint32_t now)
{
	const unsigned m = p->nunits;
	if (m == 0) { st->stage = 0; st->rot_chg = now; return; }
	if (st->stage > m) st->stage = (uint8_t)m;
	if (st->stage < m && T >= tgt + (int)st->stage * s->temp_step_dC && el(now, st->stage_chg) >= s->temp_start_delay_ms) {
		st->stage++; st->stage_chg = now;
	} else if (st->stage > 0 && T < tgt + ((int)st->stage - 1) * s->temp_step_dC - s->temp_hyst_dC) {
		st->stage--;
		if (st->stage == 0 && s->temp_rotate) rot_advance(st, p);
	}
	if (st->stage == 0 || st->stage >= m) st->rot_chg = now;
	else if (s->temp_rotate_ms && el(now, st->rot_chg) >= s->temp_rotate_ms) { rot_advance(st, p); st->rot_chg = now; }
	const unsigned u0 = lead_unit(p, st->rot);
	for (unsigned i = 0; i < p->n; i++) {
		if (p->unit_of[i] == 0xFF) continue;                 /* not a TEMP+AUTO fan */
		unsigned j = (p->unit_of[i] + m - u0) % m;
		bool want = j < st->stage;
		if (want != st->fan_on[i]) {
			uint32_t need = st->fan_on[i] ? s->temp_min_on_ms : s->temp_min_off_ms;
			if (el(now, st->fan_chg[i]) >= need) set_fan(st, i, want, now);
		}
	}
}

static void init_state(core_state_t *st, const core_settings_t *s, const core_inputs_t *in, const plan_t *p, uint32_t now)
{
	bool keep_lead = st->lead_req; uint8_t lead = st->rot;      /* a restored lead fan survives the reset */
	memset(st, 0, sizeof *st);
	if (keep_lead) st->rot = lead;
	st->initialized = true; st->phase = CORE_PHASE_NORMAL; st->plan_sig = p->sig;
	st->prev_valid = in->temp_valid; st->valid_since = now; st->invalid_since = now;
	st->last_temp = in->temp_valid ? in->temp_dC : s->target_dC;
	for (unsigned i = 0; i < CORE_MAX_FANS; i++) st->fan_chg[i] = now - LONG_AGO;
	st->stage_chg = now - LONG_AGO; st->rot_chg = now;
	st->sump_raw = st->sump_db = in->sump_ok; st->sump_chg = now;
	st->heater_chg = now - LONG_AGO;
}

void core_set_lead_fan(core_state_t *st, uint8_t slot)
{
	if (!st) return;
	st->rot = slot < CORE_MAX_FANS ? slot : 0; st->lead_req = true;
}
uint8_t core_get_lead_fan(const core_state_t *st) { return st ? st->rot : 0; }

/* Bad settings: ventilate. Installed fans ON when the per-fan block can be trusted, else every slot we can name. */
static void failsafe(core_outputs_t *out, const core_settings_t *s)
{
	unsigned n = (s && s->fan_count >= 1 && s->fan_count <= CORE_MAX_FANS) ? s->fan_count : CORE_MAX_FANS, inst = 0;
	memset(out, 0, sizeof *out);
	if (s && s->use_fan_cfg && n == s->fan_count) for (unsigned i = 0; i < n; i++) if (s->fan_cfg[i].installed) inst++;
	for (unsigned i = 0; i < n; i++) {
		bool on = (inst && s->use_fan_cfg) ? s->fan_cfg[i].installed : true;
		out->fan[i] = on; if (on) out->fans_on++;
	}
	out->fans_installed = out->fans_on; out->alarms = CORE_ALM_BAD_SETTINGS;
}

/* lights: flock-day program row set, else the plain minute-of-day windows */
static bool light_wanted(const core_settings_t *s, uint16_t age, unsigned m)
{
	bool on = false;
	if (s->light_prog_count) {
		uint16_t best = s->light_prog[0].from_day;       /* before the first row: the first row applies */
		for (unsigned i = 0; i < s->light_prog_count; i++) if (s->light_prog[i].from_day <= age) best = s->light_prog[i].from_day;
		for (unsigned i = 0; i < s->light_prog_count; i++) {
			unsigned a = s->light_prog[i].on_min, b = s->light_prog[i].off_min;
			if (s->light_prog[i].from_day != best || a == b) continue;
			if (a < b ? (m >= a && m < b) : (m >= a || m < b)) on = true;
		}
		return on;
	}
	for (unsigned i = 0; i < s->light_count; i++) {
		unsigned a = s->light[i].on_min, b = s->light[i].off_min;
		if (a == b) continue;
		if (a < b ? (m >= a && m < b) : (m >= a || m < b)) on = true;
	}
	return on;
}

int core_tick(const core_settings_t *s, const core_inputs_t *in, core_state_t *st, core_outputs_t *out, uint32_t now)
{
	if (!s || !in || !st || !out) return CORE_ERR_ARG;
	if (core_settings_validate(s) != CORE_OK) { failsafe(out, s); st->initialized = false; st->lead_req = true; return CORE_ERR_SETTINGS; }
	plan_t P; build_plan(s, &P);
	if (!st->initialized) init_state(st, s, in, &P, now);
	const unsigned n = s->fan_count;

	/* 2. sensor tracking */
	bool tv = in->temp_valid;
	if (tv) { st->last_temp = in->temp_dC; if (!st->prev_valid) st->valid_since = now; }
	else if (st->prev_valid) st->invalid_since = now;
	st->prev_valid = tv;
	if (!tv) { if (!st->lost && el(now, st->invalid_since) >= s->sensor_lost_ms) st->lost = true; }
	else if (st->lost && el(now, st->valid_since) >= s->sensor_recover_ms) st->lost = false;
	const int16_t T = st->last_temp;

	/* 3. effective target (RH shift needs at least one installed TEMP fan to act on) */
	int16_t tgt = target_for(s, in->age_days), eff = tgt;
	const bool rh_on = P.ntemp > 0 && s->rh_enable;
	if (rh_on && in->rh_valid) {
		if (!st->rh_active && in->rh_dPct >= s->rh_high_dPct) st->rh_active = true;
		else if (st->rh_active && in->rh_dPct <= s->rh_high_dPct - s->rh_hyst_dPct) st->rh_active = false;
	}
	if (rh_on && st->rh_active) eff = (int16_t)(tgt - s->rh_target_shift_dC);

	/* 4. phase */
	if (st->lost) st->crit = false;
	else if (!st->crit && T >= s->critical_dC) st->crit = true;
	else if (st->crit && T <= s->critical_dC - s->critical_hyst_dC) st->crit = false;
	core_phase_t ph = st->lost ? CORE_PHASE_SENSOR_LOST : (st->crit ? CORE_PHASE_CRITICAL : CORE_PHASE_NORMAL);
	if (ph != st->phase) {
		if (ph == CORE_PHASE_SENSOR_LOST) cyc_restart(&st->fb);
		if (ph == CORE_PHASE_NORMAL) reset_normal(st, &P, now);
		st->phase = ph;
	}
	if (st->plan_sig != P.sig) { st->plan_sig = P.sig; reset_normal(st, &P, now); } /* installed / role / group changed */

	/* 5. fans */
	bool res[CORE_MAX_FANS] = {0};
	if (ph == CORE_PHASE_CRITICAL) {
		for (unsigned i = 0; i < n; i++) res[i] = P.inst[i];  /* every installed fan, whatever its role or MANUAL hold */
		for (unsigned i = 0; i < n; i++) set_fan(st, i, res[i], now);
		for (unsigned i = n; i < CORE_MAX_FANS; i++) set_fan(st, i, false, now);
	} else if (ph == CORE_PHASE_SENSOR_LOST) {
		bool fb[CORE_MAX_FANS] = {0};
		cyc_eval(&st->fb, s->fb_on_ms, s->fb_off_ms, s->cycle_stagger_ms, (uint8_t)P.ninst, now, fb);
		for (unsigned i = 0; i < n; i++) res[i] = P.inst[i] && fb[P.inst_rank[i]];
		apply(st, &P, res, true, now);
	} else {
		fans_cycle(st, s, &P, T, tgt, res, now);
		apply(st, &P, res, false, now);       /* not installed, MANUAL, CYCLE+AUTO */
		fans_temp(st, s, &P, T, eff, now);    /* TEMP+AUTO, with min on/off times */
	}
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
		const int16_t pad_hot_on = s->pad_abs_temp_enable ? s->pad_temp_limit_dC : (int16_t)(tgt + s->pad_hot_above_dC);
		if (s->pad_hot_enable) {
			if (!st->pad_hot && T >= pad_hot_on) st->pad_hot = true;
			else if (st->pad_hot && T <= pad_hot_on - s->pad_hot_hyst_dC) st->pad_hot = false;
		} else st->pad_hot = false;
		bool dry_ok = s->pad_dry_enable && in->rh_valid;
		if (!dry_ok) st->pad_dry = false;
		else if (!st->pad_dry && in->rh_dPct <= s->pad_dry_rh_on_dPct && T >= s->pad_dry_min_temp_dC) st->pad_dry = true;
		else if (st->pad_dry && (in->rh_dPct >= s->pad_dry_rh_off_dPct || T < s->pad_dry_min_temp_dC)) st->pad_dry = false;
		uint8_t need = s->pad_min_fans ? s->pad_min_fans : 1;
		if (fans_on >= need) { if (!st->air_ok) { st->air_ok = true; st->air_since = now; } }
		else st->air_ok = false;
		bool airflow = st->air_ok && el(now, st->air_since) >= s->pad_airflow_delay_ms;
		bool forced = (ph == CORE_PHASE_CRITICAL);
		bool rh_block = s->pad_rh_block_enable && (!in->rh_valid || in->rh_dPct >= s->pad_rh_block_dPct);
		bool want = (st->pad_hot || st->pad_dry || forced) && st->sump_db && airflow && ph != CORE_PHASE_SENSOR_LOST && !rh_block;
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
	if (s->light_count == 0 && s->light_prog_count == 0) st->light = false;
	else if (in->time_valid) st->light = light_wanted(s, in->age_days, in->minute_of_day);
	/* time invalid: hold last state */

	/* 10. outputs */
	memset(out, 0, sizeof *out);
	for (unsigned i = 0; i < n; i++) out->fan[i] = st->fan_on[i];
	out->fans_on = fans_on; out->pad_pump = pad; out->heater = heat; out->light = st->light;
	out->phase = ph; out->eff_target_dC = eff;
	out->fans_installed = (uint8_t)P.ninst; out->fans_temp = (uint8_t)P.ntemp; out->fans_cycle = (uint8_t)P.ncyc;
	if (ph == CORE_PHASE_CRITICAL) out->alarms |= CORE_ALM_CRITICAL_HEAT;
	if (ph == CORE_PHASE_SENSOR_LOST) out->alarms |= CORE_ALM_SENSOR_LOST;
	if (st->ff_alarm) out->alarms |= CORE_ALM_FAN_FAIL_SUSPECT;
	if (s->pad_enable && !st->sump_db) out->alarms |= CORE_ALM_SUMP_LOW;
	if (s->heater_enable && !in->heater_hw_ok) out->alarms |= CORE_ALM_HEATER_HW_FAULT;
	return CORE_OK;
}

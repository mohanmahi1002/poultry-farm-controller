/* settings.c - settings file: table driven parse + clamp, versioned migration, atomic save.
 * File units are human units (degC, %RH, seconds); core units are 0.1 degC, 0.1 %RH, ms (see settings_schema.md). */
#define _POSIX_C_SOURCE 200809L
#include "settings.h"
#include "atomic_file.h"
#include "hal_json.h"
#include "json_out.h"
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define SET_FILE "settings.json"
#define SET_MAX_FILE 16384
#define CURVE_AGE_MAX 120
#define FLOCK_DAY_MAX 120      /* light_prog from_day */
#define FAN_OFFSET_MAX_C 5     /* per-fan offset_c limit, +- degC */

int settings_test_crash_after_tmp;

enum { K_BOOL, K_U8, K_U32, K_I16 };
typedef struct { const char *name; uint8_t kind; uint16_t off; double scale, lo, hi, def; } fld_t;

#define C(n, k, m, sc, lo, hi, df) { n, k, (uint16_t)offsetof(core_settings_t, m), sc, lo, hi, df }
#define A(n, k, m, sc, lo, hi, df) { n, k, (uint16_t)offsetof(app_settings_t, m), sc, lo, hi, df }

/* name, kind, core field, file->core scale, min, max, default (all min/max/default in FILE units) */
static const fld_t core_tbl[] = {
	C("fan_count", K_U8, fan_count, 1, 1, CORE_MAX_FANS, 4),
	C("target_c", K_I16, target_dC, 10, 10, 45, 25),
	C("use_age_curve", K_BOOL, use_age_curve, 1, 0, 1, 0),
	C("critical_c", K_I16, critical_dC, 10, 15, 60, 38),
	C("critical_hyst_c", K_I16, critical_hyst_dC, 10, 0, 10, 2),
	C("cycle_on_s", K_U32, cycle_on_ms, 1000, 1, 604800, 60),
	C("cycle_off_s", K_U32, cycle_off_ms, 1000, 0, 604800, 240),
	C("cycle_stagger_s", K_U32, cycle_stagger_ms, 1000, 0, 600, 5),
	C("cycle_hot_above_c", K_I16, cycle_hot_above_dC, 10, 0.1, 20, 3),
	C("cycle_hot_hyst_c", K_I16, cycle_hot_hyst_dC, 10, 0, 10, 1),
	C("cycle_hot_fans", K_U8, cycle_hot_fans, 1, 0, CORE_MAX_FANS, 0),
	C("temp_step_c", K_I16, temp_step_dC, 10, 0.1, 10, 1),
	C("temp_hyst_c", K_I16, temp_hyst_dC, 10, 0, 10, 0.5),
	C("temp_min_on_s", K_U32, temp_min_on_ms, 1000, 0, 3600, 30),
	C("temp_min_off_s", K_U32, temp_min_off_ms, 1000, 0, 3600, 30),
	C("temp_start_delay_s", K_U32, temp_start_delay_ms, 1000, 0, 3600, 10),
	C("temp_rotate", K_BOOL, temp_rotate, 1, 0, 1, 1),
	C("temp_rotate_s", K_U32, temp_rotate_ms, 1000, 0, 604800, 0),
	C("rh_enable", K_BOOL, rh_enable, 1, 0, 1, 0),
	C("rh_high_pct", K_I16, rh_high_dPct, 10, 0, 100, 70),
	C("rh_hyst_pct", K_I16, rh_hyst_dPct, 10, 0, 50, 5),
	C("rh_target_shift_c", K_I16, rh_target_shift_dC, 10, 0, 10, 2),
	C("sensor_lost_s", K_U32, sensor_lost_ms, 1000, 1, 3600, 60),
	C("sensor_recover_s", K_U32, sensor_recover_ms, 1000, 0, 3600, 10),
	C("fb_on_s", K_U32, fb_on_ms, 1000, 1, 86400, 180),
	C("fb_off_s", K_U32, fb_off_ms, 1000, 0, 86400, 120),
	C("ff_enable", K_BOOL, ff_enable, 1, 0, 1, 1),
	C("ff_window_s", K_U32, ff_window_ms, 1000, 1, 7200, 600),
	C("ff_rise_c", K_I16, ff_rise_dC, 10, 0.1, 10, 0.5),
	C("pad_enable", K_BOOL, pad_enable, 1, 0, 1, 0),
	C("pad_hot_above_c", K_I16, pad_hot_above_dC, 10, 0, 20, 3),
	C("pad_hot_hyst_c", K_I16, pad_hot_hyst_dC, 10, 0, 10, 1),
	C("pad_dry_enable", K_BOOL, pad_dry_enable, 1, 0, 1, 0),
	C("pad_dry_rh_on_pct", K_I16, pad_dry_rh_on_dPct, 10, 0, 100, 40),
	C("pad_dry_rh_off_pct", K_I16, pad_dry_rh_off_dPct, 10, 0, 100, 50),
	C("pad_dry_min_temp_c", K_I16, pad_dry_min_temp_dC, 10, 0, 50, 20),
	C("pad_min_fans", K_U8, pad_min_fans, 1, 0, CORE_MAX_FANS, 1),
	C("pad_airflow_delay_s", K_U32, pad_airflow_delay_ms, 1000, 0, 600, 5),
	C("pad_pulse_on_s", K_U32, pad_pulse_on_ms, 1000, 0, 3600, 0),
	C("pad_pulse_off_s", K_U32, pad_pulse_off_ms, 1000, 0, 3600, 0),
	C("sump_debounce_s", K_U32, sump_debounce_ms, 1000, 0, 600, 3),
	C("heater_enable", K_BOOL, heater_enable, 1, 0, 1, 0),
	C("heater_on_below_c", K_I16, heater_on_below_dC, 10, 0.1, 20, 5),
	C("heater_off_below_c", K_I16, heater_off_below_dC, 10, -5, 20, 2),
	C("heater_min_on_s", K_U32, heater_min_on_ms, 1000, 0, 3600, 10),
	C("heater_min_off_s", K_U32, heater_min_off_ms, 1000, 0, 3600, 10),
	C("heater_max_on_s", K_U32, heater_max_on_ms, 1000, 0, 86400, 0),
	C("heater_max_fans", K_U8, heater_max_fans, 1, 0, CORE_MAX_FANS, 1),
	C("pad_hot_enable", K_BOOL, pad_hot_enable, 1, 0, 1, 1),
	C("pad_abs_temp_enable", K_BOOL, pad_abs_temp_enable, 1, 0, 1, 0),
	C("pad_temp_limit_c", K_I16, pad_temp_limit_dC, 10, 0, 60, 0),
	C("pad_rh_block_enable", K_BOOL, pad_rh_block_enable, 1, 0, 1, 0),
	C("pad_rh_block_pct", K_I16, pad_rh_block_dPct, 10, 0, 100, 0),
};

static const fld_t app_tbl[] = {
	A("sample_interval_s", K_U32, sample_interval_s, 1, 1, 86400, 60),
	A("manual_default_s", K_U32, manual_default_s, 1, 10, 86400, 14400),
	A("manual_max_s", K_U32, manual_max_s, 1, 60, 86400, 14400),
	A("retention_days", K_U32, retention_days, 1, 1, 3650, 30),
	A("safe_min_c", K_I16, safe_min_dC, 10, -20, 50, 5),
	A("safe_max_c", K_I16, safe_max_dC, 10, 0, 80, 45),
};

#define NCORE (sizeof core_tbl / sizeof core_tbl[0])
#define NAPP (sizeof app_tbl / sizeof app_tbl[0])

/* ---- raw field access (memcpy: no aliasing or alignment assumptions) ---- */

static int64_t fld_raw(const fld_t *f, const void *base)
{
	const char *p = (const char *)base + f->off;
	switch (f->kind) {
	case K_BOOL: { bool v; memcpy(&v, p, sizeof v); return v ? 1 : 0; }
	case K_U8: { uint8_t v; memcpy(&v, p, sizeof v); return v; }
	case K_U32: { uint32_t v; memcpy(&v, p, sizeof v); return v; }
	default: { int16_t v; memcpy(&v, p, sizeof v); return v; }
	}
}

static void fld_set(const fld_t *f, void *base, int64_t r)
{
	char *p = (char *)base + f->off;
	switch (f->kind) {
	case K_BOOL: { bool v = r != 0; memcpy(p, &v, sizeof v); break; }
	case K_U8: { uint8_t v = (uint8_t)r; memcpy(p, &v, sizeof v); break; }
	case K_U32: { uint32_t v = (uint32_t)r; memcpy(p, &v, sizeof v); break; }
	default: { int16_t v = (int16_t)r; memcpy(p, &v, sizeof v); break; }
	}
}

/* ---- report helpers ---- */

static int fail(settings_report_t *rep, const char *what, const char *why)
{
	if (what) snprintf(rep->err, sizeof rep->err, "%s: %s", what, why);
	else snprintf(rep->err, sizeof rep->err, "%s", why);
	return -1;
}

static void list_add(char *dst, size_t n, const char *name)
{
	size_t l = strlen(dst), k = strlen(name);
	if (l + k + 2 > n) return;               /* list full: silently stop adding */
	if (l) dst[l++] = ',';
	memcpy(dst + l, name, k + 1);
}

static double clamp_rep(double x, double lo, double hi, const char *name, settings_report_t *rep)
{
	if (x < lo) { list_add(rep->clamped, sizeof rep->clamped, name); return lo; }
	if (x > hi) { list_add(rep->clamped, sizeof rep->clamped, name); return hi; }
	return x;
}

/* ---- defaults ---- */

void settings_defaults(app_settings_t *s)
{
	memset(s, 0, sizeof *s);
	core_settings_default(&s->core);
	core_settings_expand_fans(&s->core);      /* schema v2: always the per-fan block (slots < fan_count installed, role fan_mode) */
	s->schema_version = SETTINGS_SCHEMA_VERSION;
	memcpy(s->engine_stop_mode, "amf", 4);
	for (size_t i = 0; i < NAPP; i++) fld_set(&app_tbl[i], s, llround(app_tbl[i].def * app_tbl[i].scale));
}

/* Test helper (not in settings.h): table defaults must equal core_settings_default(). Returns mismatches. */
int settings_selfcheck(char *why, size_t n);
int settings_selfcheck(char *why, size_t n)
{
	app_settings_t d; int bad = 0;
	settings_defaults(&d);
	for (size_t i = 0; i < NCORE; i++) {
		const fld_t *f = &core_tbl[i];
		if (fld_raw(f, &d.core) != llround(f->def * f->scale) || f->def < f->lo || f->def > f->hi) {
			if (!bad && why) snprintf(why, n, "%s", f->name);
			bad++;
		}
	}
	return bad;
}

/* ---- migration: one explicit function per schema step, index = version it migrates FROM ---- */

static char *dup_str(const char *s)
{
	size_t n = strlen(s) + 1; char *d = malloc(n);
	if (d) memcpy(d, s, n);
	return d;
}

/* rename key old->new and multiply the numeric value by factor (no-op if old missing or new present) */
static void jmove(jv_t *o, const char *oldk, const char *newk, double factor)
{
	if (o->t != J_OBJ || jget(o, newk)) return;
	for (size_t i = 0; i < o->n; i++) {
		if (strcmp(o->keys[i], oldk) != 0) continue;
		char *nk = dup_str(newk);
		if (!nk) return;
		free(o->keys[i]); o->keys[i] = nk;
		if (o->items[i]->t == J_NUM) o->items[i]->num *= factor;
		return;
	}
}

/* v0 (first prototype): temperatures as integer 0.1 degC (target_dC, critical_dC), "fans", manual time in minutes */
static int mig_v0_to_v1(jv_t *root)
{
	jmove(root, "target_dC", "target_c", 0.1);
	jmove(root, "critical_dC", "critical_c", 0.1);
	{ const jv_t *f = jget(root, "fans");     /* v0 "fans" was a NUMBER; since v2 "fans" is the per-fan array: never rename that */
	  if (f && f->t == J_NUM) jmove(root, "fans", "fan_count", 1.0); }
	jmove(root, "manual_minutes", "manual_default_s", 60.0);
	return 0;
}

/* v1 -> v2 (Fix 3): the per-fan block and the flock-day light program are new. Nothing to rewrite in the JSON itself:
 * build() sees `legacy` (file schema < 2, no `fans` array) and calls core_settings_expand_fans(), which turns the old
 * fan_count / fan_mode into fans[] (slots < fan_count installed, role = fan_mode, mode AUTO, group 0). light_prog stays empty. */
static int mig_v1_to_v2(jv_t *root) { (void)root; return 0; }

typedef int (*mig_fn)(jv_t *root);
static const mig_fn migrators[SETTINGS_SCHEMA_VERSION] = { mig_v0_to_v1, mig_v1_to_v2 };

/* Schema number: `schema_version` (v2 and later). Legacy files (v0/v1) have none: there `version` IS the schema number.
 * In v2 `version` is the change counter (contract name for `revision`), so it is only read as schema when allow_legacy. */
static int read_version(const jv_t *root, bool allow_legacy, uint32_t *ver, settings_report_t *rep)
{
	const char *nm = "schema_version";
	const jv_t *v = jget(root, nm);
	if (!v && allow_legacy) { nm = "version"; v = jget(root, nm); }
	*ver = 0;                                 /* no key = v0 */
	if (!v) return 0;
	if (v->t != J_NUM || !(v->num >= 0) || v->num != floor(v->num) || v->num > 1e6) return fail(rep, nm, "must be a non-negative integer");
	*ver = (uint32_t)v->num;
	if (*ver > SETTINGS_SCHEMA_VERSION) {
		snprintf(rep->err, sizeof rep->err, "schema version %u is newer than supported (%u)", (unsigned)*ver, (unsigned)SETTINGS_SCHEMA_VERSION);
		return -1;
	}
	return 0;
}

static int migrate(jv_t *root, uint32_t ver, settings_report_t *rep)
{
	for (uint32_t v = ver; v < SETTINGS_SCHEMA_VERSION; v++)
		if (!migrators[v] || migrators[v](root) < 0) return fail(rep, "migration", "step failed");
	return 0;
}

/* ---- field application ---- */

static int apply_tbl(const fld_t *t, size_t n, void *base, const jv_t *root, settings_report_t *rep)
{
	for (size_t i = 0; i < n; i++) {
		const jv_t *v = jget(root, t[i].name);
		if (!v) continue;
		if (t[i].kind == K_BOOL) {
			if (v->t != J_BOOL) return fail(rep, t[i].name, "wrong type, expected true/false");
			fld_set(&t[i], base, v->b ? 1 : 0);
			continue;
		}
		if (v->t != J_NUM || !isfinite(v->num)) return fail(rep, t[i].name, "wrong type, expected number");
		double x = clamp_rep(v->num, t[i].lo, t[i].hi, t[i].name, rep);
		fld_set(&t[i], base, llround(x * t[i].scale));
	}
	return 0;
}

static int parse_role(const jv_t *v, core_fan_role_t *r)   /* "cycle"/"temp", any case */
{
	if (!v || v->t != J_STR || !v->str) return -1;
	if (!strcasecmp(v->str, "cycle")) { *r = CORE_FAN_CYCLE; return 0; }
	if (!strcasecmp(v->str, "temp")) { *r = CORE_FAN_TEMP; return 0; }
	return -1;
}

static int parse_ctl(const jv_t *v, core_fan_ctl_t *c)    /* "AUTO"/"MANUAL_ON"/"MANUAL_OFF", any case */
{
	if (!v || v->t != J_STR || !v->str) return -1;
	if (!strcasecmp(v->str, "auto")) { *c = CORE_CTL_AUTO; return 0; }
	if (!strcasecmp(v->str, "manual_on")) { *c = CORE_CTL_MANUAL_ON; return 0; }
	if (!strcasecmp(v->str, "manual_off")) { *c = CORE_CTL_MANUAL_OFF; return 0; }
	return -1;
}

static const char *ctl_name(core_fan_ctl_t c) { return c == CORE_CTL_MANUAL_ON ? "MANUAL_ON" : c == CORE_CTL_MANUAL_OFF ? "MANUAL_OFF" : "AUTO"; }

static int apply_fan_mode(const jv_t *root, core_settings_t *c, settings_report_t *rep)
{
	const jv_t *v = jget(root, "fan_mode");
	if (!v) return 0;
	if (parse_role(v, &c->fan_mode) < 0) return fail(rep, "fan_mode", "expected \"cycle\" or \"temp\"");
	return 0;
}

static bool get_num(const jv_t *o, const char *key, double *out)
{
	const jv_t *v = jget(o, key);
	if (!v || v->t != J_NUM || !isfinite(v->num)) return false;
	*out = v->num;
	return true;
}

static int apply_curve(const jv_t *root, core_settings_t *c, settings_report_t *rep)
{
	const jv_t *a = jget(root, "curve");
	if (!a) return 0;
	if (a->t != J_ARR) return fail(rep, "curve", "expected array");
	if (a->n > CORE_MAX_CURVE) return fail(rep, "curve", "too many points (max 8)");
	memset(c->curve, 0, sizeof c->curve);
	c->curve_count = (uint8_t)a->n;
	for (size_t i = 0; i < a->n; i++) {
		double age, tgt; char nm[32];
		if (a->items[i]->t != J_OBJ || !get_num(a->items[i], "age_days", &age) || !get_num(a->items[i], "target_c", &tgt))
			return fail(rep, "curve", "each point needs numeric age_days and target_c");
		snprintf(nm, sizeof nm, "curve[%u].age_days", (unsigned)i);
		c->curve[i].age_days = (uint16_t)llround(clamp_rep(age, 0, CURVE_AGE_MAX, nm, rep));
		snprintf(nm, sizeof nm, "curve[%u].target_c", (unsigned)i);
		c->curve[i].target_dC = (int16_t)llround(clamp_rep(tgt, 10, 45, nm, rep) * 10);
		if (i && c->curve[i].age_days <= c->curve[i - 1].age_days) return fail(rep, "curve", "ages not strictly ascending");
	}
	return 0;
}

static int apply_lights(const jv_t *root, core_settings_t *c, settings_report_t *rep)
{
	const jv_t *a = jget(root, "lights");
	if (!a) return 0;
	if (a->t != J_ARR) return fail(rep, "lights", "expected array");
	if (a->n > CORE_MAX_LIGHT_WIN) return fail(rep, "lights", "too many windows (max 4)");
	memset(c->light, 0, sizeof c->light);
	c->light_count = (uint8_t)a->n;
	for (size_t i = 0; i < a->n; i++) {
		double on, off; char nm[32];
		if (a->items[i]->t != J_OBJ || !get_num(a->items[i], "on_min", &on) || !get_num(a->items[i], "off_min", &off))
			return fail(rep, "lights", "each window needs numeric on_min and off_min");
		snprintf(nm, sizeof nm, "lights[%u].on_min", (unsigned)i);
		c->light[i].on_min = (uint16_t)llround(clamp_rep(on, 0, 1439, nm, rep));
		snprintf(nm, sizeof nm, "lights[%u].off_min", (unsigned)i);
		c->light[i].off_min = (uint16_t)llround(clamp_rep(off, 0, 1439, nm, rep));
	}
	return 0;
}

/* --- per-fan block (schema v2) --- */

static void slot_reset(app_settings_t *t, unsigned i, bool installed)
{
	t->core.fan_cfg[i].installed = installed; t->core.fan_cfg[i].role = t->core.fan_mode;
	t->core.fan_cfg[i].ctl = CORE_CTL_AUTO; t->core.fan_cfg[i].group = 0;
	t->fan_offset_dC[i] = 0;
}

/* fan_count changed: slots above the new count are cleared; new slots start installed (simple clients) or NOT installed
 * (when the document lists its own fans[], so nothing is installed by accident). */
static void resize_fans(app_settings_t *t, unsigned oldn, bool explicit_fans)
{
	unsigned n = t->core.fan_count;
	for (unsigned i = n; i < CORE_MAX_FANS; i++) slot_reset(t, i, false);
	for (unsigned i = oldn; i < n; i++) slot_reset(t, i, !explicit_fans);
}

/* fans[]: merge per id. Keys of an entry that are missing keep the current value of that fan. */
static int apply_fans(const jv_t *root, app_settings_t *t, settings_report_t *rep)
{
	const jv_t *a = jget(root, "fans"); bool seen[CORE_MAX_FANS] = { false };
	if (!a) return 0;
	if (a->t != J_ARR) return fail(rep, "fans", "expected array");
	if (a->n > CORE_MAX_FANS) return fail(rep, "fans", "too many entries (max 16)");
	for (size_t i = 0; i < a->n; i++) {
		const jv_t *e = a->items[i], *v; double id; char nm[40], why[64];
		if (e->t != J_OBJ || !get_num(e, "id", &id)) return fail(rep, "fans", "each entry needs a numeric id");
		if (id != floor(id) || id < 1 || id > CORE_MAX_FANS) return fail(rep, "fans", "id must be an integer 1..16");
		unsigned slot = (unsigned)id - 1;
		if (slot >= t->core.fan_count) return fail(rep, "fans", "id is above fan_count");
		if (seen[slot]) return fail(rep, "fans", "duplicate id");
		seen[slot] = true;
		core_fan_cfg_t c = t->core.fan_cfg[slot]; int16_t off = t->fan_offset_dC[slot];
		if ((v = jget(e, "installed"))) {
			if (v->t != J_BOOL) return fail(rep, "fans", "installed must be true/false");
			c.installed = v->b;
		}
		if ((v = jget(e, "role")) && parse_role(v, &c.role) < 0) { snprintf(why, sizeof why, "fan %u role must be CYCLE or TEMP", slot + 1); return fail(rep, "fans", why); }
		if ((v = jget(e, "mode")) && parse_ctl(v, &c.ctl) < 0) { snprintf(why, sizeof why, "fan %u mode must be AUTO, MANUAL_ON or MANUAL_OFF", slot + 1); return fail(rep, "fans", why); }
		if ((v = jget(e, "group"))) {
			if (v->t != J_NUM || !isfinite(v->num)) return fail(rep, "fans", "group must be a number");
			snprintf(nm, sizeof nm, "fans[%u].group", slot + 1);
			c.group = (uint8_t)llround(clamp_rep(v->num, 0, CORE_MAX_STAGE_GROUP, nm, rep));
		}
		if ((v = jget(e, "offset_c"))) {
			if (v->t != J_NUM || !isfinite(v->num)) return fail(rep, "fans", "offset_c must be a number");
			snprintf(nm, sizeof nm, "fans[%u].offset_c", slot + 1);
			off = (int16_t)llround(clamp_rep(v->num, -FAN_OFFSET_MAX_C, FAN_OFFSET_MAX_C, nm, rep) * 10);
		}
		t->core.fan_cfg[slot] = c; t->fan_offset_dC[slot] = off;
	}
	return 0;
}

/* MANUAL fan modes are never restored from disk: a hold has an expiry (daemon cmdq), the file has none. */
static void drop_manual(app_settings_t *t, settings_report_t *rep)
{
	for (unsigned i = 0; i < CORE_MAX_FANS; i++) {
		char nm[32];
		if (t->core.fan_cfg[i].ctl == CORE_CTL_AUTO) continue;
		t->core.fan_cfg[i].ctl = CORE_CTL_AUTO;
		snprintf(nm, sizeof nm, "fans[%u].mode", i + 1);
		list_add(rep->clamped, sizeof rep->clamped, nm);
	}
}

static int apply_light_prog(const jv_t *root, core_settings_t *c, settings_report_t *rep)
{
	const jv_t *a = jget(root, "light_prog");
	if (!a) return 0;
	if (a->t != J_ARR) return fail(rep, "light_prog", "expected array");
	if (a->n > CORE_MAX_LIGHT_PROG) return fail(rep, "light_prog", "too many rows (max 24)");
	core_light_prog_t tmp[CORE_MAX_LIGHT_PROG]; memset(tmp, 0, sizeof tmp);
	for (size_t i = 0; i < a->n; i++) {
		double fd, on, off; char nm[40];
		if (a->items[i]->t != J_OBJ || !get_num(a->items[i], "from_day", &fd) || !get_num(a->items[i], "on_min", &on) || !get_num(a->items[i], "off_min", &off))
			return fail(rep, "light_prog", "each row needs numeric from_day, on_min and off_min");
		snprintf(nm, sizeof nm, "light_prog[%u].from_day", (unsigned)i);
		tmp[i].from_day = (uint16_t)llround(clamp_rep(fd, 0, FLOCK_DAY_MAX, nm, rep));
		snprintf(nm, sizeof nm, "light_prog[%u].on_min", (unsigned)i);
		tmp[i].on_min = (uint16_t)llround(clamp_rep(on, 0, 1439, nm, rep));
		snprintf(nm, sizeof nm, "light_prog[%u].off_min", (unsigned)i);
		tmp[i].off_min = (uint16_t)llround(clamp_rep(off, 0, 1439, nm, rep));
		if (i && tmp[i].from_day < tmp[i - 1].from_day) return fail(rep, "light_prog", "from_day must not decrease (rows sorted by day)");
	}
	memcpy(c->light_prog, tmp, sizeof tmp);
	c->light_prog_count = (uint8_t)a->n;
	return 0;
}

/* change counter of a FILE: `revision`, or (v2 files) `version`. Both present and different = reject. */
static int apply_revision(const jv_t *root, app_settings_t *t, settings_report_t *rep)
{
	const char *keys[2] = { "revision", jget(root, "schema_version") ? "version" : NULL };
	bool have = false; double val = 0;
	for (int k = 0; k < 2; k++) {
		const jv_t *v = keys[k] ? jget(root, keys[k]) : NULL;
		if (!v) continue;
		if (v->t != J_NUM || !(v->num >= 0) || v->num > 4294967295.0) return fail(rep, keys[k], "must be a non-negative integer");
		if (have && v->num != val) return fail(rep, "version", "version and revision differ");
		have = true; val = v->num;
	}
	if (have) t->revision = (uint32_t)val;
	return 0;
}

/* relations that clamping cannot repair */
static int check_structure(const app_settings_t *t, settings_report_t *rep)
{
	const core_settings_t *c = &t->core;
	if (c->critical_dC <= c->target_dC) return fail(rep, "critical_c", "must be above target_c");
	if (c->heater_off_below_dC >= c->heater_on_below_dC) return fail(rep, "heater_off_below_c", "must be below heater_on_below_c");
	if (c->pad_dry_enable && c->pad_dry_rh_off_dPct <= c->pad_dry_rh_on_dPct) return fail(rep, "pad_dry_rh_off_pct", "must be above pad_dry_rh_on_pct");
	unsigned inst = 0;
	for (unsigned i = 0; i < c->fan_count && i < CORE_MAX_FANS; i++) if (c->fan_cfg[i].installed) inst++;
	if (inst == 0) return fail(rep, "fans", "at least one fan must be installed");   /* zero TEMP fans is allowed, zero fans is not */
	return 0;
}

/* relations that can be repaired by clamping to the related value (reported) */
static void cross_clamp(app_settings_t *t, settings_report_t *rep)
{
	core_settings_t *c = &t->core;
	if (c->cycle_hot_fans > c->fan_count) { c->cycle_hot_fans = c->fan_count; list_add(rep->clamped, sizeof rep->clamped, "cycle_hot_fans"); }
	if (c->pad_min_fans > c->fan_count) { c->pad_min_fans = c->fan_count; list_add(rep->clamped, sizeof rep->clamped, "pad_min_fans"); }
	if (t->manual_default_s > t->manual_max_s) { t->manual_default_s = t->manual_max_s; list_add(rep->clamped, sizeof rep->clamped, "manual_default_s"); }
}

static bool known_key(const char *k)
{
	static const char *const extra[] = { "version", "schema_version", "base_version", "revision", "fan_mode", "curve", "lights", "fans", "light_prog", "flock_start_date", "engine_stop_mode", "feed_schedule" };
	for (size_t i = 0; i < NCORE; i++) if (!strcmp(k, core_tbl[i].name)) return true;
	for (size_t i = 0; i < NAPP; i++) if (!strcmp(k, app_tbl[i].name)) return true;
	for (size_t i = 0; i < sizeof extra / sizeof extra[0]; i++) if (!strcmp(k, extra[i])) return true;
	return false;
}

static void list_unknown(const jv_t *root, settings_report_t *rep)
{
	for (size_t i = 0; i < root->n; i++)
		if (!known_key(root->keys[i])) list_add(rep->unknown, sizeof rep->unknown, root->keys[i]);
}

static int contract_keys(const jv_t *o, const char *path, const char *const *allowed, char *err, size_t en);
static int parse_hhmm(const char *v, uint16_t *minute)
{
	int h, m;
	if (!v || !minute || strlen(v) != 5 || v[2] != ':' ||
	    v[0] < '0' || v[0] > '9' || v[1] < '0' || v[1] > '9' ||
	    v[3] < '0' || v[3] > '9' || v[4] < '0' || v[4] > '9') return -1;
	h = (v[0] - '0') * 10 + (v[1] - '0');
	m = (v[3] - '0') * 10 + (v[4] - '0');
	if (h > 23 || m > 59) return -1;
	*minute = (uint16_t)(h * 60 + m); return 0;
}
static int apply_contract_extra(jv_t *root, app_settings_t *t, settings_report_t *rep)
{
	const jv_t *v = jget(root, "flock_start_date");
	if (v) {
		if (v->t != J_STR || (v->str && *v->str && strlen(v->str) != 10)) return fail(rep, "flock_start_date", "must be YYYY-MM-DD string");
		if (v->str && *v->str) {
			int64_t midnight_utc = 0;
			if (settings_flock_date_to_utc(v->str, 0, &midnight_utc) < 0)
				return fail(rep, "flock_start_date", "invalid calendar date; expected YYYY-MM-DD");
			memcpy(t->flock_start_date, v->str, 11);
		} else t->flock_start_date[0] = 0;
	}
	v = jget(root, "engine_stop_mode");
	if (v) {
		if (v->t != J_STR || !v->str || strcmp(v->str, "amf")) return fail(rep, "engine_stop_mode", "GEN_STOP not commissioned; only AMF is supported");
		memcpy(t->engine_stop_mode, "amf", 4);
	}
	v = jget(root, "feed_schedule");
	if (v) {
		if (v->t != J_ARR || v->n > SETTINGS_MAX_FEED_SCHEDULE) return fail(rep, "feed_schedule", "must be an array of at most 6 rows");
		settings_feed_schedule_t rows[SETTINGS_MAX_FEED_SCHEDULE]; memset(rows,0,sizeof rows);
		for (size_t i=0;i<v->n;i++) {
			const jv_t *r=v->items[i], *tv=jget(r,"time"); double secs=0; uint16_t minute=0;
			static const char *const fkeys[]={"time","secs",NULL};
			if (!r || contract_keys(r,"feed_schedule[]",fkeys,(char *)rep->err,sizeof rep->err)<0 || !tv || tv->t!=J_STR || parse_hhmm(tv->str,&minute)<0 || !get_num(r,"secs",&secs) || secs<1 || secs>3600 || floor(secs)!=secs) return fail(rep,"feed_schedule[]","each row needs time HH:MM and integer secs 1..3600");
			rows[i].minute_of_day=minute; rows[i].duration_s=(uint32_t)secs;
			if (i && rows[i].minute_of_day <= rows[i-1].minute_of_day) return fail(rep,"feed_schedule","rows must be sorted by time with no duplicates");
		}
		t->feed_schedule_count=(uint8_t)v->n; memcpy(t->feed_schedule,rows,sizeof rows);
	}
	return 0;
}

typedef enum { BUILD_FILE, BUILD_PUT } build_mode_t;

/* FILE: start from defaults, migrate old schemas, read the counter from the file, never restore MANUAL.
 * PUT : start from *base (merge), schema must be 2, counter is handled by settings_put(). */
static int build(jv_t *root, const app_settings_t *base, build_mode_t mode, app_settings_t *out, settings_report_t *rep)
{
	app_settings_t t; uint32_t ver = SETTINGS_SCHEMA_VERSION;
	if (root->t != J_OBJ) return fail(rep, NULL, "root must be a JSON object");
	if (read_version(root, mode == BUILD_FILE, &ver, rep) < 0) return -1;
	if (mode == BUILD_FILE) { if (migrate(root, ver, rep) < 0) return -1; settings_defaults(&t); }
	else {
		if (jget(root, "schema_version") && ver < SETTINGS_SCHEMA_VERSION) return fail(rep, "schema_version", "a settings change must use schema_version 2");
		t = *base;
	}
	const bool legacy = mode == BUILD_FILE && ver < SETTINGS_SCHEMA_VERSION;
	const bool has_fans = jget(root, "fans") != NULL;
	const unsigned oldn = t.core.fan_count;
	if (apply_tbl(core_tbl, NCORE, &t.core, root, rep) < 0 || apply_tbl(app_tbl, NAPP, &t, root, rep) < 0 || apply_contract_extra(root, &t, rep) < 0) return -1;
	if (apply_fan_mode(root, &t.core, rep) < 0 || apply_curve(root, &t.core, rep) < 0 || apply_lights(root, &t.core, rep) < 0) return -1;
	if (legacy && !has_fans) {
		core_settings_expand_fans(&t.core);                        /* v0/v1 file: fan_count + fan_mode become the fan block */
		memset(t.fan_offset_dC, 0, sizeof t.fan_offset_dC);
	} else {
		resize_fans(&t, oldn, has_fans);
		if (!has_fans && jget(root, "fan_mode"))                  /* shortcut: fan_mode alone sets the role of every installed fan */
			for (unsigned i = 0; i < t.core.fan_count; i++) if (t.core.fan_cfg[i].installed) t.core.fan_cfg[i].role = t.core.fan_mode;
		if (apply_fans(root, &t, rep) < 0) return -1;
	}
	t.core.use_fan_cfg = true;
	if (apply_light_prog(root, &t.core, rep) < 0) return -1;
	if (mode == BUILD_FILE) {
		if (apply_revision(root, &t, rep) < 0) return -1;
		drop_manual(&t, rep);
	}
	cross_clamp(&t, rep);
	list_unknown(root, rep);
	if (check_structure(&t, rep) < 0) return -1;
	if (core_settings_validate(&t.core) != CORE_OK) return fail(rep, NULL, "core validation failed");
	if (t.safe_min_dC >= t.safe_max_dC) return fail(rep, "safe_min_c/safe_max_c", "safe_min_c must be below safe_max_c");
	t.schema_version = SETTINGS_SCHEMA_VERSION;
	*out = t;
	return 0;
}

static jv_t *parse_doc(const char *json, size_t len, settings_report_t *rep)
{
	char jerr[96] = { 0 };
	if (!json || len == 0 || len > SET_MAX_FILE) { fail(rep, NULL, "empty or oversize input"); return NULL; }
	char *txt = malloc(len + 1);              /* init/PUT path only, never in the 1 s loop */
	if (!txt) { fail(rep, NULL, "out of memory"); return NULL; }
	memcpy(txt, json, len); txt[len] = 0;
	jv_t *root = json_parse(txt, jerr, sizeof jerr);
	free(txt);
	if (!root) fail(rep, NULL, jerr[0] ? jerr : "json parse failed");
	return root;
}

int settings_parse(const char *json, size_t len, app_settings_t *out, settings_report_t *rep)
{
	settings_report_t local;
	if (!rep) rep = &local;
	memset(rep, 0, sizeof *rep);
	if (!out) return fail(rep, NULL, "empty or oversize input");
	jv_t *root = parse_doc(json, len, rep);
	if (!root) return -1;
	int rc = build(root, NULL, BUILD_FILE, out, rep);
	json_free(root);
	return rc;
}

/* base version of a PUT: `base_version`, or the aliases `version` / `revision`. 1 = found, 0 = none, -1 = error */
static int read_base(const jv_t *root, uint32_t *base, settings_report_t *rep)
{
	static const char *const keys[] = { "base_version", "version", "revision" };
	bool have = false; double val = 0;
	for (size_t k = 0; k < sizeof keys / sizeof keys[0]; k++) {
		const jv_t *v = jget(root, keys[k]);
		if (!v) continue;
		if (v->t != J_NUM || !(v->num >= 0) || v->num != floor(v->num) || v->num > 4294967295.0) return fail(rep, keys[k], "must be a non-negative integer");
		if (have && v->num != val) return fail(rep, "base_version", "base_version, version and revision differ");
		have = true; val = v->num;
	}
	if (have) *base = (uint32_t)val;
	return have ? 1 : 0;
}

int settings_put(const app_settings_t *cur, const char *json, size_t len, app_settings_t *out, settings_report_t *rep)
{
	settings_report_t local; uint32_t base = 0; app_settings_t t;
	if (!rep) rep = &local;
	memset(rep, 0, sizeof *rep);
	if (!cur || !out) { fail(rep, NULL, "empty or oversize input"); return SET_PUT_INVALID; }
	jv_t *root = parse_doc(json, len, rep);
	if (!root) return SET_PUT_INVALID;
	if (root->t != J_OBJ) { fail(rep, NULL, "root must be a JSON object"); json_free(root); return SET_PUT_INVALID; }
	int b = read_base(root, &base, rep);
	if (b < 0) { json_free(root); return SET_PUT_INVALID; }
	if (b == 0) { fail(rep, "base_version", "missing: send the version these settings are based on"); json_free(root); return SET_PUT_NO_BASE; }
	if (base != cur->revision) {
		snprintf(rep->err, sizeof rep->err, "base_version: stale (sent %u, current %u), read the settings again", (unsigned)base, (unsigned)cur->revision);
		json_free(root); return SET_PUT_STALE;
	}
	int rc = build(root, cur, BUILD_PUT, &t, rep);
	json_free(root);
	if (rc < 0) return SET_PUT_INVALID;
	t.revision = cur->revision + 1;
	*out = t;
	return SET_PUT_OK;
}


/* ---- website contract-E adapter ---------------------------------------- */
static int contract_fail(char *err, size_t en, const char *path, const char *why)
{
    if (err && en) snprintf(err, en, "%s: %s", path, why);
    return -1;
}
static int contract_keys(const jv_t *o, const char *path, const char *const *allowed, char *err, size_t en)
{
    if (!o) return 0;
    if (o->t != J_OBJ) return contract_fail(err, en, path, "must be an object");
    for (size_t i = 0; i < o->n; i++) {
        int found = 0;
        for (size_t k = 0; allowed[k]; k++) if (!strcmp(o->keys[i], allowed[k])) { found = 1; break; }
        if (!found) {
            char p[128]; snprintf(p, sizeof p, "%s.%s", path, o->keys[i]);
            return contract_fail(err, en, p, "unknown contract-E key");
        }
    }
    return 0;
}
static int contract_num(const jv_t *o, const char *key, double factor, jw_t *w, const char *dst, char *err, size_t en)
{
    const jv_t *v = jget(o, key);
    if (!v) return 0;
    if (v->t != J_NUM || !isfinite(v->num)) { char p[128]; snprintf(p, sizeof p, "%s", key); return contract_fail(err, en, p, "must be a finite number"); }
    jw_dbl(w, dst, v->num * factor, 3);
    return 0;
}
static int contract_bool(const jv_t *o, const char *key, jw_t *w, const char *dst, char *err, size_t en)
{
    const jv_t *v = jget(o, key);
    if (!v) return 0;
    if (v->t != J_BOOL) { char p[128]; snprintf(p, sizeof p, "%s", key); return contract_fail(err, en, p, "must be true or false"); }
    jw_bool(w, dst, v->b); return 0;
}
static int contract_unsupported(const jv_t *o, const char *key, const char *path, char *err, size_t en)
{
    if (!o || !jget(o, key)) return 0;
    char p[128]; snprintf(p, sizeof p, "%s.%s", path, key);
    return contract_fail(err, en, p, "has no native daemon-v2 control/storage mapping; field was not applied");
}
static int contract_object(const jv_t *root, const char *key, const jv_t **out, char *err, size_t en)
{
    const jv_t *v = jget(root, key); *out = v;
    if (v && v->t != J_OBJ) return contract_fail(err, en, key, "must be an object");
    return 0;
}

int settings_contract_e_to_native(const char *json, size_t len, char *out, size_t cap, char *err, size_t en)
{
    static const char *const root_keys[] = { "version", "base_version", "updated_at", "updated_by", "flock_start_date", "clock_policy", "cycle", "temp", "humidity", "pad", "heater", "lights", "feed", "power", "limits", "manual", "fans", NULL };
    static const char *const cycle_keys[] = { "x_on_min", "y_off_min", "stagger_s", "hot_override_above_c", NULL };
    static const char *const temp_keys[] = { "target_c", "age_curve", "step_c", "hysteresis_c", "min_on_s", "min_off_s", "start_delay_s", "rotate", "rh_influence", "stage_groups", "start_offset_c", NULL };
    static const char *const rh_keys[] = { "on", "above_pct", "shift_c", NULL };
    static const char *const humidity_keys[] = { "rh_low_limit", "pad_rh_block", NULL };
    static const char *const pad_keys[] = { "temp_limit_c", "delay_min", "min_temp_c", "pulse_on_min", "pulse_off_min", "min_on_s", "min_off_s", "sump_float_enabled", NULL };
    static const char *const heater_keys[] = { "on_offset_c", "off_offset_c", "max_fans_on", NULL };
    static const char *const lights_keys[] = { "program", "manual_expiry_min", NULL };
    static const char *const limits_keys[] = { "critical_temp_c", "safe_min_c", "safe_max_c", "sensor_lost_s", NULL };
    static const char *const manual_keys[] = { "default_expiry_min", "hold_allowed", NULL };
    static const char *const fan_keys[] = { "id", "installed", "role", "mode", "offset_c", "group", NULL };
    static const char *const curve_keys[] = { "day", "target_c", NULL };
    static const char *const light_row_keys[] = { "from_day", "on_h", "off_h", NULL };
    static const char *const power_keys[] = { "engine_stop_mode", NULL };
    const jv_t *root = NULL, *cycle = NULL, *temp = NULL, *rh = NULL, *humidity = NULL;
    const jv_t *pad = NULL, *heater = NULL, *lights = NULL, *program = NULL, *limits = NULL, *manual = NULL, *fans = NULL, *feed = NULL, *power = NULL;
    char perr[128] = ""; uint32_t base = 0; const jv_t *bv; jw_t w;
    if (err && en) err[0] = 0;
    if (!json || !out || cap == 0 || len == 0 || len > SET_MAX_FILE) return contract_fail(err, en, "settings", "empty or oversize contract document");
    root = json_parse(json, perr, sizeof perr);
    if (!root) return contract_fail(err, en, "settings", perr[0] ? perr : "invalid JSON");
    if (root->t != J_OBJ) { json_free((jv_t *)root); return contract_fail(err, en, "settings", "must be an object"); }
    if (contract_keys(root, "settings", root_keys, err, en) < 0) goto bad;
    bv = jget(root, "base_version"); if (!bv) bv = jget(root, "version");
    if (!bv || bv->t != J_NUM || !isfinite(bv->num) || bv->num < 0 || bv->num > 4294967295.0 || floor(bv->num) != bv->num) {
        contract_fail(err, en, "base_version", "contract-E document must include integer version/base_version"); goto bad;
    }
    base = (uint32_t)bv->num;
    if (contract_object(root, "cycle", &cycle, err, en) < 0 || contract_object(root, "temp", &temp, err, en) < 0 ||
        contract_object(root, "humidity", &humidity, err, en) < 0 || contract_object(root, "pad", &pad, err, en) < 0 ||
        contract_object(root, "heater", &heater, err, en) < 0 || contract_object(root, "lights", &lights, err, en) < 0 ||
        contract_object(root, "limits", &limits, err, en) < 0 || contract_object(root, "manual", &manual, err, en) < 0 ||
        contract_object(root, "feed", &feed, err, en) < 0 || contract_object(root, "power", &power, err, en) < 0) goto bad;
    if (cycle && contract_keys(cycle, "cycle", cycle_keys, err, en) < 0) goto bad;
    if (temp && contract_keys(temp, "temp", temp_keys, err, en) < 0) goto bad;
    if (humidity && contract_keys(humidity, "humidity", humidity_keys, err, en) < 0) goto bad;
    if (pad && contract_keys(pad, "pad", pad_keys, err, en) < 0) goto bad;
    if (heater && contract_keys(heater, "heater", heater_keys, err, en) < 0) goto bad;
    if (lights && contract_keys(lights, "lights", lights_keys, err, en) < 0) goto bad;
    if (limits && contract_keys(limits, "limits", limits_keys, err, en) < 0) goto bad;
    if (manual && contract_keys(manual, "manual", manual_keys, err, en) < 0) goto bad;
    if (feed && contract_keys(feed, "feed", (const char *const[]){"schedule",NULL}, err, en) < 0) goto bad;
    if (power && contract_keys(power, "power", power_keys, err, en) < 0) goto bad;
    if (temp && contract_object(temp, "rh_influence", &rh, err, en) < 0) goto bad;
    if (rh && contract_keys(rh, "temp.rh_influence", rh_keys, err, en) < 0) goto bad;
    if (lights) { program = jget(lights, "program"); if (program && program->t != J_ARR) { contract_fail(err, en, "lights.program", "must be an array"); goto bad; } }
    fans = jget(root, "fans");
    if (fans && (fans->t != J_ARR || fans->n != CORE_MAX_FANS)) { contract_fail(err, en, "fans", "must contain exactly 16 per-fan entries"); goto bad; }
    if (fans) for (size_t i = 0; i < fans->n; i++) if (contract_keys(fans->items[i], "fans[]", fan_keys, err, en) < 0) goto bad;
    if (temp && contract_unsupported(temp, "stage_groups", "temp", err, en) < 0) goto bad;
    if (temp && contract_unsupported(temp, "start_offset_c", "temp", err, en) < 0) goto bad;
    if (pad && (contract_unsupported(pad, "min_on_s", "pad", err, en) < 0 || contract_unsupported(pad, "min_off_s", "pad", err, en) < 0 || contract_unsupported(pad, "sump_float_enabled", "pad", err, en) < 0)) goto bad;
    if (lights && contract_unsupported(lights, "manual_expiry_min", "lights", err, en) < 0) goto bad;
    if (power) {
        const jv_t *mode=jget(power,"engine_stop_mode");
        if (mode && (mode->t!=J_STR || !mode->str || strcmp(mode->str,"amf"))) { contract_fail(err,en,"power.engine_stop_mode","GEN_STOP not commissioned; only AMF is supported"); goto bad; }
    }
    if (manual && contract_unsupported(manual, "hold_allowed", "manual", err, en) < 0) goto bad;
    if (jget(root, "clock_policy") || jget(root, "updated_at") || jget(root, "updated_by")) {
        contract_fail(err, en, "settings", "clock_policy/updated_at/updated_by are metadata-only and not board control settings"); goto bad;
    }
    if (root->n > 0) {
        const jv_t *v;
        static const char *const supported_root[] = { "version", "base_version", "flock_start_date", "cycle", "temp", "humidity", "pad", "heater", "lights", "feed", "power", "limits", "manual", "fans", NULL };
        for (size_t i = 0; i < root->n; i++) {
            int ok = 0; for (size_t k = 0; supported_root[k]; k++) if (!strcmp(root->keys[i], supported_root[k])) ok = 1;
            if (!ok) { char p[96]; snprintf(p, sizeof p, "%s", root->keys[i]); contract_fail(err, en, p, "has no native daemon-v2 mapping; field was not applied"); goto bad; }
            (void)v;
        }
    }
    jw_init(&w, out, cap); jw_obj_begin(&w, NULL); jw_int(&w, "schema_version", SETTINGS_SCHEMA_VERSION); jw_uint(&w, "base_version", base);
    if (cycle) {
        if (contract_num(cycle, "x_on_min", 60.0, &w, "cycle_on_s", err, en) < 0 || contract_num(cycle, "y_off_min", 60.0, &w, "cycle_off_s", err, en) < 0 || contract_num(cycle, "stagger_s", 1.0, &w, "cycle_stagger_s", err, en) < 0 || contract_num(cycle, "hot_override_above_c", 1.0, &w, "cycle_hot_above_c", err, en) < 0) { json_free((jv_t *)root); return -1; }
    }
    if (temp) {
        if (contract_num(temp, "target_c", 1.0, &w, "target_c", err, en) < 0 || contract_num(temp, "step_c", 1.0, &w, "temp_step_c", err, en) < 0 || contract_num(temp, "hysteresis_c", 1.0, &w, "temp_hyst_c", err, en) < 0 || contract_num(temp, "min_on_s", 1.0, &w, "temp_min_on_s", err, en) < 0 || contract_num(temp, "min_off_s", 1.0, &w, "temp_min_off_s", err, en) < 0 || contract_num(temp, "start_delay_s", 1.0, &w, "temp_start_delay_s", err, en) < 0 || contract_bool(temp, "rotate", &w, "temp_rotate", err, en) < 0) { json_free((jv_t *)root); return -1; }
        if (rh && (contract_bool(rh, "on", &w, "rh_enable", err, en) < 0 || contract_num(rh, "above_pct", 1.0, &w, "rh_high_pct", err, en) < 0 || contract_num(rh, "shift_c", 1.0, &w, "rh_target_shift_c", err, en) < 0)) { json_free((jv_t *)root); return -1; }
        const jv_t *curve = jget(temp, "age_curve");
        if (curve) {
            if (curve->t != J_ARR || curve->n > CORE_MAX_CURVE) { contract_fail(err, en, "temp.age_curve", "must be an array with at most 8 points"); json_free((jv_t *)root); return -1; }
            jw_bool(&w, "use_age_curve", true); jw_arr_begin(&w, "curve");
            for (size_t i = 0; i < curve->n; i++) {
                const jv_t *pt = curve->items[i]; double day, target;
                if (contract_keys(pt, "temp.age_curve[]", curve_keys, err, en) < 0 || !get_num(pt, "day", &day) || !get_num(pt, "target_c", &target)) { contract_fail(err, en, "temp.age_curve[]", "each point needs numeric day and target_c"); json_free((jv_t *)root); return -1; }
                jw_obj_begin(&w, NULL); jw_int(&w, "age_days", (int64_t)llround(day)); jw_dbl(&w, "target_c", target, 2); jw_obj_end(&w);
            }
            jw_arr_end(&w);
        }
    }
    if (pad && (contract_num(pad, "delay_min", 60.0, &w, "pad_airflow_delay_s", err, en) < 0 || contract_num(pad, "min_temp_c", 1.0, &w, "pad_dry_min_temp_c", err, en) < 0 || contract_num(pad, "pulse_on_min", 60.0, &w, "pad_pulse_on_s", err, en) < 0 || contract_num(pad, "pulse_off_min", 60.0, &w, "pad_pulse_off_s", err, en) < 0)) { json_free((jv_t *)root); return -1; }
    if (heater && contract_num(heater, "max_fans_on", 1.0, &w, "heater_max_fans", err, en) < 0) { json_free((jv_t *)root); return -1; }
    if (limits && (contract_num(limits, "critical_temp_c", 1.0, &w, "critical_c", err, en) < 0 || contract_num(limits, "sensor_lost_s", 1.0, &w, "sensor_lost_s", err, en) < 0 || contract_num(limits, "safe_min_c", 1.0, &w, "safe_min_c", err, en) < 0 || contract_num(limits, "safe_max_c", 1.0, &w, "safe_max_c", err, en) < 0)) { json_free((jv_t *)root); return -1; }
    if (manual && contract_num(manual, "default_expiry_min", 60.0, &w, "manual_default_s", err, en) < 0) { json_free((jv_t *)root); return -1; }
    if (jget(root,"flock_start_date")) {
        const jv_t *fd=jget(root,"flock_start_date"); int64_t flock_utc=0;
        if(fd->t!=J_STR || !fd->str || (*fd->str && settings_flock_date_to_utc(fd->str,0,&flock_utc)<0)) {
            contract_fail(err,en,"flock_start_date","must be a real calendar date in YYYY-MM-DD format");
            json_free((jv_t *)root); return -1;
        }
        jw_str(&w,"flock_start_date",fd->str);
    }
    if (humidity && jget(humidity,"rh_low_limit")) {
        double low=0; if(!get_num(humidity,"rh_low_limit",&low) || low<0 || low>95) { contract_fail(err,en,"humidity.rh_low_limit","must be 0..95 percent so the 5-point release hysteresis remains valid"); json_free((jv_t *)root); return -1; }
        jw_bool(&w,"pad_enable",true); jw_bool(&w,"pad_dry_enable",true); jw_dbl(&w,"pad_dry_rh_on_pct",low,1); jw_dbl(&w,"pad_dry_rh_off_pct",low+5.0>100.0?100.0:low+5.0,1);
    }
    if (humidity && jget(humidity,"pad_rh_block")) {
        double block=0; if(!get_num(humidity,"pad_rh_block",&block) || block<0 || block>100) { contract_fail(err,en,"humidity.pad_rh_block","must be 0..100 percent"); json_free((jv_t *)root); return -1; }
        jw_bool(&w,"pad_enable",true); jw_bool(&w,"pad_rh_block_enable",true); jw_dbl(&w,"pad_rh_block_pct",block,1);
    }
    if (pad && jget(pad,"temp_limit_c")) {
        double limit=0; if(!get_num(pad,"temp_limit_c",&limit) || limit<0 || limit>60) { contract_fail(err,en,"pad.temp_limit_c","must be 0..60 C"); json_free((jv_t *)root); return -1; }
        jw_bool(&w,"pad_enable",true); jw_bool(&w,"pad_hot_enable",true); jw_bool(&w,"pad_abs_temp_enable",true); jw_dbl(&w,"pad_temp_limit_c",limit,1);
    }
    if (heater && (jget(heater,"on_offset_c") || jget(heater,"off_offset_c"))) {
        const jv_t *on=jget(heater,"on_offset_c"), *off=jget(heater,"off_offset_c");
        if ((on && (on->t!=J_NUM || !isfinite(on->num) || on->num < -20 || on->num > 0)) || (off && (off->t!=J_NUM || !isfinite(off->num) || off->num < -20 || off->num > 5))) { contract_fail(err,en,"heater","on_offset_c must be -20..0 and off_offset_c -20..5 C"); json_free((jv_t *)root); return -1; }
        jw_bool(&w,"heater_enable",true);
        if (on) jw_dbl(&w,"heater_on_below_c",-on->num,2);
        if (off) jw_dbl(&w,"heater_off_below_c",-off->num,2);
    }
    if (power && jget(power,"engine_stop_mode")) { const jv_t *m=jget(power,"engine_stop_mode"); jw_str(&w,"engine_stop_mode",m->str); }
    if (feed && jget(feed,"schedule")) {
        const jv_t *a=jget(feed,"schedule"); if(a->t!=J_ARR || a->n>SETTINGS_MAX_FEED_SCHEDULE) { contract_fail(err,en,"feed.schedule","must be an array of at most 6 rows"); json_free((jv_t *)root); return -1; }
        jw_arr_begin(&w,"feed_schedule");
        for(size_t i=0;i<a->n;i++) { const jv_t *r=a->items[i], *tm; double secs=0; uint16_t minute=0;
            static const char *const schedule_keys[]={"time","secs",NULL};
            if(!r || r->t!=J_OBJ || contract_keys(r,"feed.schedule[]",schedule_keys,err,en)<0) { json_free((jv_t *)root); return -1; }
            tm=jget(r,"time");
            if(!tm || tm->t!=J_STR || parse_hhmm(tm->str,&minute)<0 || !get_num(r,"secs",&secs) || secs<1 || secs>3600 || floor(secs)!=secs) { contract_fail(err,en,"feed.schedule[]","each row needs time HH:MM and integer secs 1..3600"); json_free((jv_t *)root); return -1; }
            if(i) { const jv_t *pr=a->items[i-1], *pt=jget(pr,"time"); uint16_t pm=0; if(!pt || pt->t!=J_STR || parse_hhmm(pt->str,&pm)<0 || minute<=pm) { contract_fail(err,en,"feed.schedule","rows must be sorted by time with no duplicates"); json_free((jv_t *)root); return -1; } }
            jw_obj_begin(&w,NULL); jw_str(&w,"time",tm->str); jw_uint(&w,"secs",(uint32_t)secs); jw_obj_end(&w);
        }
        jw_arr_end(&w);
    }
    if (program) {
        if (program->n > CORE_MAX_LIGHT_PROG) { contract_fail(err, en, "lights.program", "too many rows"); json_free((jv_t *)root); return -1; }
        jw_arr_begin(&w, "light_prog");
        for (size_t i = 0; i < program->n; i++) {
            const jv_t *pt = program->items[i]; double day, on, off;
            if (contract_keys(pt, "lights.program[]", light_row_keys, err, en) < 0 || !get_num(pt, "from_day", &day) || !get_num(pt, "on_h", &on) || !get_num(pt, "off_h", &off)) { contract_fail(err, en, "lights.program[]", "each row needs from_day, on_h and off_h numbers"); json_free((jv_t *)root); return -1; }
            jw_obj_begin(&w, NULL); jw_int(&w, "from_day", (int64_t)llround(day)); jw_dbl(&w, "on_min", on * 60.0, 2); jw_dbl(&w, "off_min", off * 60.0, 2); jw_obj_end(&w);
        }
        jw_arr_end(&w);
    }
    if (fans) {
        jw_int(&w, "fan_count", CORE_MAX_FANS); jw_arr_begin(&w, "fans");
        for (size_t i = 0; i < fans->n; i++) {
            const jv_t *f = fans->items[i], *v; double id;
            if (!get_num(f, "id", &id) || id < 1 || id > CORE_MAX_FANS || floor(id) != id) { contract_fail(err, en, "fans[]", "id must be an integer 1..16"); json_free((jv_t *)root); return -1; }
            jw_obj_begin(&w, NULL); jw_int(&w, "id", (int64_t)id);
            if ((v=jget(f,"installed"))) { if(v->t!=J_BOOL) { contract_fail(err,en,"fans[].installed","must be boolean"); json_free((jv_t *)root); return -1; } jw_bool(&w,"installed",v->b); }
            if ((v=jget(f,"role"))) { if(v->t!=J_STR) { contract_fail(err,en,"fans[].role","must be string"); json_free((jv_t *)root); return -1; } jw_str(&w,"role",v->str); }
            if ((v=jget(f,"mode"))) { if(v->t!=J_STR) { contract_fail(err,en,"fans[].mode","must be string"); json_free((jv_t *)root); return -1; } jw_str(&w,"mode",v->str); }
            if (contract_num(f,"group",1.0,&w,"group",err,en)<0 || contract_num(f,"offset_c",1.0,&w,"offset_c",err,en)<0) { json_free((jv_t *)root); return -1; }
            jw_obj_end(&w);
        }
        jw_arr_end(&w);
    }
    jw_obj_end(&w);
    int n = jw_finish(&w);
    json_free((jv_t *)root);
    if (n < 0) return contract_fail(err, en, "settings", "translated daemon document exceeds output buffer");
    return n;
bad:
    json_free((jv_t *)root); return -1;
}

/* Convert a local calendar date (YYYY-MM-DD) to UTC midnight using the configured timezone offset. */
int settings_flock_date_to_utc(const char *date, int tz_offset_min, int64_t *utc_out)
{
	int y=0,m=0,d=0; char tail=0; int64_t era,yoe,doy,doe,days;
	if (!date || !utc_out || sscanf(date,"%4d-%2d-%2d%c",&y,&m,&d,&tail)!=3 || y<1970 || y>9999 || m<1 || m>12 || d<1 || d>31) return -1;
	int mdays[]={31,28,31,30,31,30,31,31,30,31,30,31};
	bool leap=(y%4==0 && (y%100!=0 || y%400==0)); if (leap) mdays[1]=29;
	if (d>mdays[m-1]) return -1;
	y -= m <= 2; era=(y>=0?y:y-399)/400; yoe=y-era*400;
	doy=(153*(m+(m>2?-3:9))+2)/5+d-1; doe=yoe*365+yoe/4-yoe/100+doy;
	days=era*146097+doe-719468;
	*utc_out=days*86400-(int64_t)tz_offset_min*60;
	return 0;
}

/* ---- output ---- */

static void emit(jw_t *w, const fld_t *f, const void *base)
{
	int64_t r = fld_raw(f, base);
	if (f->kind == K_BOOL) jw_bool(w, f->name, r != 0);
	else if (f->scale == 1 || (f->scale == 1000 && r % 1000 == 0)) jw_int(w, f->name, r / (int64_t)f->scale);
	else jw_dbl(w, f->name, (double)r / f->scale, f->scale >= 1000 ? 3 : 1);
}

static void emit_tbl(jw_t *w, const fld_t *t, size_t n, const void *base)
{
	for (size_t i = 0; i < n; i++) emit(w, &t[i], base);
}

int settings_to_json(const app_settings_t *s, char *buf, size_t n)
{
	jw_t w; const core_settings_t *c = &s->core;
	jw_init(&w, buf, n);
	jw_obj_begin(&w, NULL);
	jw_int(&w, "schema_version", SETTINGS_SCHEMA_VERSION);
	jw_uint(&w, "version", s->revision);            /* contract name of the change counter */
	jw_uint(&w, "revision", s->revision);           /* same number, old name kept */
	jw_str(&w, "fan_mode", c->fan_mode == CORE_FAN_CYCLE ? "cycle" : "temp");   /* default role of new fans (legacy key) */
	emit_tbl(&w, core_tbl, NCORE, c);
	jw_arr_begin(&w, "curve");
	for (unsigned i = 0; i < c->curve_count && i < CORE_MAX_CURVE; i++) {
		jw_obj_begin(&w, NULL);
		jw_int(&w, "age_days", c->curve[i].age_days);
		jw_dbl(&w, "target_c", c->curve[i].target_dC / 10.0, 1);
		jw_obj_end(&w);
	}
	jw_arr_end(&w);
	jw_arr_begin(&w, "lights");
	for (unsigned i = 0; i < c->light_count && i < CORE_MAX_LIGHT_WIN; i++) {
		jw_obj_begin(&w, NULL);
		jw_int(&w, "on_min", c->light[i].on_min);
		jw_int(&w, "off_min", c->light[i].off_min);
		jw_obj_end(&w);
	}
	jw_arr_end(&w);
	jw_arr_begin(&w, "light_prog");
	for (unsigned i = 0; i < c->light_prog_count && i < CORE_MAX_LIGHT_PROG; i++) {
		jw_obj_begin(&w, NULL);
		jw_int(&w, "from_day", c->light_prog[i].from_day);
		jw_int(&w, "on_min", c->light_prog[i].on_min);
		jw_int(&w, "off_min", c->light_prog[i].off_min);
		jw_obj_end(&w);
	}
	jw_arr_end(&w);
	jw_arr_begin(&w, "fans");
	for (unsigned i = 0; i < c->fan_count && i < CORE_MAX_FANS; i++) {
		jw_obj_begin(&w, NULL);
		jw_int(&w, "id", (int64_t)i + 1);
		jw_bool(&w, "installed", c->fan_cfg[i].installed);
		jw_str(&w, "role", c->fan_cfg[i].role == CORE_FAN_CYCLE ? "CYCLE" : "TEMP");
		jw_str(&w, "mode", ctl_name(c->fan_cfg[i].ctl));
		jw_int(&w, "group", c->fan_cfg[i].group);
		jw_dbl(&w, "offset_c", s->fan_offset_dC[i] / 10.0, 1);
		jw_obj_end(&w);
	}
	jw_arr_end(&w);
	emit_tbl(&w, app_tbl, NAPP, s);
	jw_str(&w, "flock_start_date", s->flock_start_date);
	jw_str(&w, "engine_stop_mode", s->engine_stop_mode[0] ? s->engine_stop_mode : "amf");
	jw_arr_begin(&w, "feed_schedule");
	for (unsigned i=0;i<s->feed_schedule_count && i<SETTINGS_MAX_FEED_SCHEDULE;i++) {
		char hhmm[8]; unsigned m=s->feed_schedule[i].minute_of_day;
		snprintf(hhmm,sizeof hhmm,"%02u:%02u",m/60u,m%60u);
		jw_obj_begin(&w,NULL); jw_str(&w,"time",hhmm); jw_uint(&w,"secs",s->feed_schedule[i].duration_s); jw_obj_end(&w);
	}
	jw_arr_end(&w);
	jw_obj_end(&w);
	return jw_finish(&w);
}

/* ---- files ---- */

static int check_content(const char *d, size_t n)
{
	app_settings_t t; settings_report_t r;
	return settings_parse(d, n, &t, &r);
}

static int try_file(const char *dir, const char *suffix, app_settings_t *out, settings_report_t *rep)
{
	static char buf[SET_MAX_FILE + 1];
	char path[AF_PATH]; size_t n;
	int k = snprintf(path, sizeof path, "%s/%s%s", dir, SET_FILE, suffix);
	if (k < 0 || k >= (int)sizeof path) return fail(rep, NULL, "path too long");
	if (af_read(path, buf, sizeof buf, &n) < 0) return fail(rep, NULL, "file missing or unreadable");
	return settings_parse(buf, n, out, rep);
}

int settings_load(const char *dir, app_settings_t *out, settings_report_t *rep)
{
	settings_report_t local, r; app_settings_t t; char why[96];
	if (!rep) rep = &local;
	memset(&r, 0, sizeof r);
	if (dir && try_file(dir, "", &t, &r) == 0) { *out = t; *rep = r; rep->origin = SET_SRC_FILE; return SET_SRC_FILE; }
	snprintf(why, sizeof why, "%s", r.err);
	if (dir && try_file(dir, ".bak", &t, &r) == 0) { *out = t; *rep = r; rep->origin = SET_SRC_BAK; return SET_SRC_BAK; }
	settings_defaults(out);
	memset(rep, 0, sizeof *rep);
	snprintf(rep->err, sizeof rep->err, "%s", why);
	rep->origin = SET_SRC_DEFAULTS;
	return SET_SRC_DEFAULTS;
}

int settings_save(const char *dir, const app_settings_t *s)
{
	char buf[SET_MAX_FILE];
	if (!dir || !s || core_settings_validate(&s->core) != CORE_OK) return -1;
	int n = settings_to_json(s, buf, sizeof buf);
	if (n < 0) return -1;
	return af_write(dir, SET_FILE, buf, (size_t)n, check_content, &settings_test_crash_after_tmp);
}

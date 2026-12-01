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

#define SET_FILE "settings.json"
#define SET_MAX_FILE 16384
#define CURVE_AGE_MAX 120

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
};

static const fld_t app_tbl[] = {
	A("sample_interval_s", K_U32, sample_interval_s, 1, 1, 86400, 60),
	A("manual_default_s", K_U32, manual_default_s, 1, 10, 86400, 1800),
	A("manual_max_s", K_U32, manual_max_s, 1, 60, 86400, 14400),
	A("retention_days", K_U32, retention_days, 1, 1, 3650, 30),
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
	s->schema_version = SETTINGS_SCHEMA_VERSION;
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
	jmove(root, "fans", "fan_count", 1.0);
	jmove(root, "manual_minutes", "manual_default_s", 60.0);
	return 0;
}

typedef int (*mig_fn)(jv_t *root);
static const mig_fn migrators[SETTINGS_SCHEMA_VERSION] = { mig_v0_to_v1 };

static int read_version(const jv_t *root, uint32_t *ver, settings_report_t *rep)
{
	const jv_t *v = jget(root, "version");
	*ver = 0;                                 /* no version key = v0 */
	if (!v) return 0;
	if (v->t != J_NUM || !(v->num >= 0) || v->num != floor(v->num) || v->num > 1e6) return fail(rep, "version", "must be a non-negative integer");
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

static int apply_fan_mode(const jv_t *root, core_settings_t *c, settings_report_t *rep)
{
	const jv_t *v = jget(root, "fan_mode");
	if (!v) return 0;
	if (v->t == J_STR && v->str && strcmp(v->str, "cycle") == 0) c->fan_mode = CORE_FAN_CYCLE;
	else if (v->t == J_STR && v->str && strcmp(v->str, "temp") == 0) c->fan_mode = CORE_FAN_TEMP;
	else return fail(rep, "fan_mode", "expected \"cycle\" or \"temp\"");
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

static int apply_revision(const jv_t *root, app_settings_t *t, settings_report_t *rep)
{
	const jv_t *v = jget(root, "revision");
	if (!v) return 0;
	if (v->t != J_NUM || !(v->num >= 0) || v->num > 4294967295.0) return fail(rep, "revision", "must be a non-negative integer");
	t->revision = (uint32_t)v->num;
	return 0;
}

/* relations that clamping cannot repair */
static int check_structure(const app_settings_t *t, settings_report_t *rep)
{
	const core_settings_t *c = &t->core;
	if (c->critical_dC <= c->target_dC) return fail(rep, "critical_c", "must be above target_c");
	if (c->heater_off_below_dC >= c->heater_on_below_dC) return fail(rep, "heater_off_below_c", "must be below heater_on_below_c");
	if (c->pad_dry_enable && c->pad_dry_rh_off_dPct <= c->pad_dry_rh_on_dPct) return fail(rep, "pad_dry_rh_off_pct", "must be above pad_dry_rh_on_pct");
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
	static const char *const extra[] = { "version", "revision", "fan_mode", "curve", "lights" };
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

static int build(jv_t *root, app_settings_t *out, settings_report_t *rep)
{
	app_settings_t t; uint32_t ver;
	if (root->t != J_OBJ) return fail(rep, NULL, "root must be a JSON object");
	if (read_version(root, &ver, rep) < 0 || migrate(root, ver, rep) < 0) return -1;
	settings_defaults(&t);
	if (apply_tbl(core_tbl, NCORE, &t.core, root, rep) < 0 || apply_tbl(app_tbl, NAPP, &t, root, rep) < 0) return -1;
	if (apply_fan_mode(root, &t.core, rep) < 0 || apply_curve(root, &t.core, rep) < 0 || apply_lights(root, &t.core, rep) < 0) return -1;
	if (apply_revision(root, &t, rep) < 0) return -1;
	cross_clamp(&t, rep);
	list_unknown(root, rep);
	if (check_structure(&t, rep) < 0) return -1;
	if (core_settings_validate(&t.core) != CORE_OK) return fail(rep, NULL, "core validation failed");
	t.schema_version = SETTINGS_SCHEMA_VERSION;
	*out = t;
	return 0;
}

int settings_parse(const char *json, size_t len, app_settings_t *out, settings_report_t *rep)
{
	settings_report_t local; char jerr[96] = { 0 };
	if (!rep) rep = &local;
	memset(rep, 0, sizeof *rep);
	if (!json || !out || len == 0 || len > SET_MAX_FILE) return fail(rep, NULL, "empty or oversize input");
	char *txt = malloc(len + 1);              /* init/PUT path only, never in the 1 s loop */
	if (!txt) return fail(rep, NULL, "out of memory");
	memcpy(txt, json, len); txt[len] = 0;
	jv_t *root = json_parse(txt, jerr, sizeof jerr);
	free(txt);
	if (!root) return fail(rep, NULL, jerr[0] ? jerr : "json parse failed");
	int rc = build(root, out, rep);
	json_free(root);
	return rc;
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
	jw_int(&w, "version", SETTINGS_SCHEMA_VERSION);
	jw_uint(&w, "revision", s->revision);
	jw_str(&w, "fan_mode", c->fan_mode == CORE_FAN_CYCLE ? "cycle" : "temp");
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
	emit_tbl(&w, app_tbl, NAPP, s);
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

#define _POSIX_C_SOURCE 200809L
/* STUB of Part 1 settings. Knows only a subset of core fields (see tbl). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "settings.h"
#include "json_out.h"
#include "minijson.h"
int settings_test_crash_after_tmp = 0;
typedef struct { const char *key; int bits; long lo, hi; } fld_t;   /* bits: 8,16,32 | 1 = bool */
static const fld_t tbl[] = {
	{ "core.fan_count", 8, 1, CORE_MAX_FANS }, { "core.fan_mode", 8, 0, 1 },
	{ "core.target_dC", 16, 100, 400 }, { "core.critical_dC", 16, -1000, 1000 },
	{ "core.pad_enable", 1, 0, 1 }, { "core.heater_enable", 1, 0, 1 },
	{ "sample_interval_s", 32, 5, 3600 }, { "manual_default_s", 32, 60, 86400 },
	{ "manual_max_s", 32, 60, 86400 }, { "retention_days", 32, 1, 3650 },
	{ "schema_version", 32, 0, 1000000 }, { "revision", 32, 0, 4000000000L },
};
#define NT (sizeof tbl / sizeof tbl[0])
void settings_defaults(app_settings_t *s)
{
	memset(s, 0, sizeof *s);
	core_settings_default(&s->core);
	s->schema_version = SETTINGS_SCHEMA_VERSION; s->sample_interval_s = 60;
	s->manual_default_s = 1800; s->manual_max_s = 14400; s->retention_days = 90;
}
static void *addr(app_settings_t *s, const char *k)
{
	if (!strcmp(k, "core.fan_count")) return &s->core.fan_count;
	if (!strcmp(k, "core.fan_mode")) return &s->core.fan_mode;
	if (!strcmp(k, "core.target_dC")) return &s->core.target_dC;
	if (!strcmp(k, "core.critical_dC")) return &s->core.critical_dC;
	if (!strcmp(k, "core.pad_enable")) return &s->core.pad_enable;
	if (!strcmp(k, "core.heater_enable")) return &s->core.heater_enable;
	if (!strcmp(k, "sample_interval_s")) return &s->sample_interval_s;
	if (!strcmp(k, "manual_default_s")) return &s->manual_default_s;
	if (!strcmp(k, "manual_max_s")) return &s->manual_max_s;
	if (!strcmp(k, "retention_days")) return &s->retention_days;
	if (!strcmp(k, "schema_version")) return &s->schema_version;
	return &s->revision;
}
static long getv(app_settings_t *s, const fld_t *f)
{
	void *p = addr(s, f->key);
	if (f->bits == 1) return *(bool *)p;
	if (f->bits == 8) return f->key[5] == 'f' && f->key[9] == 'm' ? (long)*(core_fan_mode_t *)p : *(uint8_t *)p;
	if (f->bits == 16) return *(int16_t *)p;
	return (long)*(uint32_t *)p;
}
static void setv(app_settings_t *s, const fld_t *f, long v)
{
	void *p = addr(s, f->key);
	if (f->bits == 1) *(bool *)p = v != 0;
	else if (!strcmp(f->key, "core.fan_mode")) *(core_fan_mode_t *)p = (core_fan_mode_t)v;
	else if (f->bits == 8) *(uint8_t *)p = (uint8_t)v;
	else if (f->bits == 16) *(int16_t *)p = (int16_t)v;
	else *(uint32_t *)p = (uint32_t)v;
}
static void note(char *dst, size_t n, const char *name)
{
	size_t l = strlen(dst);
	if (l + strlen(name) + 3 >= n) return;
	snprintf(dst + l, n - l, "%s%s", l ? ", " : "", name);
}
int settings_parse(const char *json, size_t len, app_settings_t *out, settings_report_t *rep)
{
	static mj_doc_t d;
	settings_report_t dummy; if (!rep) rep = &dummy;
	memset(rep, 0, sizeof *rep);
	settings_defaults(out);
	if (mj_parse(json, len, &d)) { snprintf(rep->err, sizeof rep->err, "bad json"); return -1; }
	for (int i = 0; i < d.n; i++) {
		const fld_t *f = NULL; long v;
		if (d.kv[i].kind == 'a') continue;
		for (size_t k = 0; k < NT; k++) if (!strcmp(tbl[k].key, d.kv[i].key)) f = &tbl[k];
		if (!f) { note(rep->unknown, sizeof rep->unknown, d.kv[i].key); continue; }
		if (d.kv[i].kind != 'n' && d.kv[i].kind != 'b') { snprintf(rep->err, sizeof rep->err, "%s: wrong type", f->key); return -1; }
		v = strtol(d.kv[i].val, NULL, 10);
		if (v < f->lo) { v = f->lo; note(rep->clamped, sizeof rep->clamped, f->key); }
		if (v > f->hi) { v = f->hi; note(rep->clamped, sizeof rep->clamped, f->key); }
		setv(out, f, v);
	}
	if (out->manual_default_s > out->manual_max_s) { out->manual_default_s = out->manual_max_s; note(rep->clamped, sizeof rep->clamped, "manual_default_s"); }
	return 0;
}
int settings_to_json(const app_settings_t *s, char *buf, size_t n)
{
	jw_t w; app_settings_t *m = (app_settings_t *)s;
	jw_init(&w, buf, n); jw_obj_begin(&w, NULL);
	for (size_t i = 0; i < NT; i++) {
		const char *k = tbl[i].key; long v = getv(m, &tbl[i]);
		if (!strncmp(k, "core.", 5)) continue;
		jw_int(&w, k, v);
	}
	jw_obj_begin(&w, "core");
	for (size_t i = 0; i < NT; i++) {
		if (strncmp(tbl[i].key, "core.", 5)) continue;
		if (tbl[i].bits == 1) jw_bool(&w, tbl[i].key + 5, getv(m, &tbl[i]) != 0);
		else jw_int(&w, tbl[i].key + 5, getv(m, &tbl[i]));
	}
	jw_obj_end(&w); jw_obj_end(&w);
	return jw_finish(&w);
}
static void path(char *o, size_t n, const char *dir, const char *f) { snprintf(o, n, "%s/%s", dir, f); }
int settings_save(const char *dir, const app_settings_t *s)
{
	char j[1024], a[300], t[300], b[300]; FILE *f;
	if (settings_to_json(s, j, sizeof j) < 0) return -1;
	path(a, sizeof a, dir, "settings.json"); path(t, sizeof t, dir, "settings.json.tmp"); path(b, sizeof b, dir, "settings.json.bak");
	if (!(f = fopen(t, "wb"))) return -1;
	fputs(j, f); fclose(f);
	if (settings_test_crash_after_tmp) return -1;
	rename(a, b);
	return rename(t, a);
}
static int try_file(const char *p, app_settings_t *o, settings_report_t *rep)
{
	static char buf[4096]; size_t n;
	if (mj_read_file(p, buf, sizeof buf, &n)) return -1;
	return settings_parse(buf, n, o, rep);
}
int settings_load(const char *dir, app_settings_t *out, settings_report_t *rep)
{
	char p[300]; settings_report_t dummy; if (!rep) rep = &dummy;
	path(p, sizeof p, dir, "settings.json");
	if (!try_file(p, out, rep)) { rep->origin = SET_SRC_FILE; return 0; }
	path(p, sizeof p, dir, "settings.json.bak");
	if (!try_file(p, out, rep)) { rep->origin = SET_SRC_BAK; return 0; }
	settings_defaults(out); rep->origin = SET_SRC_DEFAULTS;
	return 0;
}

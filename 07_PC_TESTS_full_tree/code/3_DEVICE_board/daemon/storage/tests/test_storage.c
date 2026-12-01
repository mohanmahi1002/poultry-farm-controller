/* test_storage.c - storage layer scenarios. No hardware; fake clock injected through engine_utc_now.
 * Build: make -f storage.mk test-storage */
#define _POSIX_C_SOURCE 200809L
#include "test_storage.h"
#include "engine_time.h"
#include "hal_json.h"
#include "json_out.h"
#include "logstore.h"
#include "settings.h"
#include "state_store.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

extern int settings_selfcheck(char *why, size_t n);
extern int state_test_crash_after_tmp;

static int sc_fail, total_pass, total_fail;
#define EXPECT(c) do { if (!(c)) { sc_fail++; printf("    expect failed: %s (line %d)\n", #c, __LINE__); } } while (0)

static int64_t fake_now = 1700000000;
static int64_t fake_clock(void) { return fake_now; }

static char tdir[96], tdir2[112];

static void new_dir(void)
{
	snprintf(tdir, sizeof tdir, "/tmp/stor_XXXXXX");
	if (!mkdtemp(tdir)) { perror("mkdtemp"); exit(2); }
}

static void rm_dir(const char *d)
{
	DIR *dp = opendir(d); struct dirent *e; char p[512];
	if (!dp) return;
	while ((e = readdir(dp))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		snprintf(p, sizeof p, "%s/%s", d, e->d_name);
		if (unlink(p) < 0) rmdir(p);
	}
	closedir(dp);
	rmdir(d);
}

static void fpath(char *o, const char *name) { snprintf(o, 256, "%s/%s", tdir, name); }

static void write_text(const char *name, const char *text)
{
	char p[256]; FILE *f;
	fpath(p, name);
	f = fopen(p, "w");
	if (f) { fputs(text, f); fclose(f); }
}

static bool exists(const char *name) { char p[256]; struct stat st; fpath(p, name); return stat(p, &st) == 0; }

static void scenario(const char *name, void (*fn)(void))
{
	sc_fail = 0;
	new_dir();
	fn();
	rm_dir(tdir);
	if (sc_fail) { total_fail++; printf("FAIL %s\n", name); }
	else { total_pass++; printf("PASS %s\n", name); }
}

/* ================= json_out ================= */

static void t_json_out(void)
{
	char b[256]; jw_t w; char err[64] = { 0 };
	jw_init(&w, b, sizeof b);
	jw_obj_begin(&w, NULL);
	jw_int(&w, "a", 1);
	jw_str(&w, "s", "x\"y\n\x01");
	jw_arr_begin(&w, "arr");
	jw_obj_begin(&w, NULL); jw_bool(&w, "b", true); jw_obj_end(&w);
	jw_obj_begin(&w, NULL); jw_null(&w, "n"); jw_obj_end(&w);
	jw_arr_end(&w);
	jw_dbl(&w, "d", 1.25, 2);
	jw_uint(&w, "u", UINT64_MAX);
	jw_obj_end(&w);
	EXPECT(jw_finish(&w) > 0);
	EXPECT(!strcmp(b, "{\"a\":1,\"s\":\"x\\\"y\\n\\u0001\",\"arr\":[{\"b\":true},{\"n\":null}],\"d\":1.25,\"u\":18446744073709551615}"));
	jv_t *v = json_parse(b, err, sizeof err);
	EXPECT(v != NULL);
	json_free(v);
	jw_init(&w, b, 10);                       /* overflow is reported, never written past the buffer */
	jw_obj_begin(&w, NULL); jw_str(&w, "key", "a long value that does not fit"); jw_obj_end(&w);
	EXPECT(jw_finish(&w) == -1);
	jw_init(&w, b, sizeof b);                 /* unbalanced */
	jw_obj_begin(&w, NULL);
	EXPECT(jw_finish(&w) == -1);
}

/* ================= settings ================= */

static void t_set_selfcheck(void)
{
	char why[64] = { 0 };
	EXPECT(settings_selfcheck(why, sizeof why) == 0);
	if (why[0]) printf("    table default differs from core: %s\n", why);
}

static void t_set_roundtrip(void)
{
	app_settings_t d, p; settings_report_t r; char a[8192], b[8192];
	settings_defaults(&d);
	EXPECT(settings_to_json(&d, a, sizeof a) > 0);
	EXPECT(settings_parse(a, strlen(a), &p, &r) == 0);
	EXPECT(settings_to_json(&p, b, sizeof b) > 0);
	EXPECT(!strcmp(a, b));
	EXPECT(r.clamped[0] == 0 && r.unknown[0] == 0);
	EXPECT(settings_parse("{}", 2, &p, &r) == 0);
	EXPECT(settings_to_json(&p, b, sizeof b) > 0 && !strcmp(a, b));   /* empty file = all defaults */
	EXPECT(settings_to_json(&d, b, 100) == -1);                       /* buffer too small */
	char e[64]; jv_t *v = json_parse(a, e, sizeof e);
	EXPECT(v != NULL);
	json_free(v);
}

static void t_set_curve_lights(void)
{
	const char *j = "{\"use_age_curve\":true,\"curve\":[{\"age_days\":0,\"target_c\":33},{\"age_days\":7,\"target_c\":31},{\"age_days\":28,\"target_c\":24}],"
	                "\"lights\":[{\"on_min\":360,\"off_min\":1200}],\"fan_mode\":\"cycle\"}";
	app_settings_t s, s2; settings_report_t r; char a[8192], b[8192];
	EXPECT(settings_parse(j, strlen(j), &s, &r) == 0);
	EXPECT(s.core.use_age_curve && s.core.curve_count == 3 && s.core.curve[1].target_dC == 310 && s.core.curve[2].age_days == 28);
	EXPECT(s.core.light_count == 1 && s.core.light[0].on_min == 360 && s.core.fan_mode == CORE_FAN_CYCLE);
	settings_to_json(&s, a, sizeof a);
	EXPECT(settings_parse(a, strlen(a), &s2, &r) == 0);
	settings_to_json(&s2, b, sizeof b);
	EXPECT(!strcmp(a, b));
}

static void t_set_clamp(void)
{
	const char *j = "{\"target_c\":99,\"critical_c\":60,\"fan_count\":20,\"cycle_on_s\":0}";
	app_settings_t s; settings_report_t r;
	EXPECT(settings_parse(j, strlen(j), &s, &r) == 0);
	EXPECT(s.core.target_dC == 450 && s.core.fan_count == CORE_MAX_FANS && s.core.cycle_on_ms == 1000);
	EXPECT(strstr(r.clamped, "target_c") && strstr(r.clamped, "fan_count") && strstr(r.clamped, "cycle_on_s"));
	j = "{\"fan_count\":2,\"pad_min_fans\":5,\"manual_default_s\":90000,\"manual_max_s\":600}";
	EXPECT(settings_parse(j, strlen(j), &s, &r) == 0);
	EXPECT(s.core.pad_min_fans == 2 && strstr(r.clamped, "pad_min_fans"));                       /* cross-field clamp */
	EXPECT(s.manual_max_s == 600 && s.manual_default_s == 600 && strstr(r.clamped, "manual_default_s"));
	EXPECT(core_settings_validate(&s.core) == CORE_OK);
}

static void reject(const char *j)
{
	app_settings_t s; settings_report_t r;
	settings_defaults(&s); s.revision = 777; s.core.target_dC = 123;
	int rc = settings_parse(j, strlen(j), &s, &r);
	if (rc >= 0 || s.revision != 777 || s.core.target_dC != 123 || !r.err[0]) { sc_fail++; printf("    not rejected cleanly: %.60s\n", j); }
}

static void t_set_structural(void)
{
	reject("{\"target_c\":\"hot\"}");
	reject("{\"use_age_curve\":1}");
	reject("{\"target_c\":30,\"critical_c\":28}");
	reject("{\"curve\":[{\"age_days\":10,\"target_c\":30},{\"age_days\":5,\"target_c\":28}]}");
	reject("{\"curve\":[{\"age_days\":3,\"target_c\":30},{\"age_days\":3,\"target_c\":28}]}");
	reject("{\"curve\":[{\"age_days\":3}]}");
	reject("{\"curve\":[{\"age_days\":1,\"target_c\":30},{\"age_days\":2,\"target_c\":30},{\"age_days\":3,\"target_c\":30},{\"age_days\":4,\"target_c\":30},"
	       "{\"age_days\":5,\"target_c\":30},{\"age_days\":6,\"target_c\":30},{\"age_days\":7,\"target_c\":30},{\"age_days\":8,\"target_c\":30},{\"age_days\":9,\"target_c\":30}]}");
	reject("{\"heater_on_below_c\":1,\"heater_off_below_c\":3}");
	reject("{\"pad_dry_enable\":true,\"pad_dry_rh_on_pct\":60,\"pad_dry_rh_off_pct\":50}");
	reject("{\"fan_mode\":\"turbo\"}");
	reject("{\"lights\":[{\"on_min\":1}]}");
	reject("not json");
	reject("[1,2]");
	reject("{\"target_c\":");
	reject("{\"version\":-1}");
}

static void t_set_unknown_missing(void)
{
	const char *j = "{\"foo\":1,\"bar\":{\"x\":2},\"target_c\":27}";
	app_settings_t s, d; settings_report_t r;
	settings_defaults(&d);
	EXPECT(settings_parse(j, strlen(j), &s, &r) == 0);
	EXPECT(strstr(r.unknown, "foo") && strstr(r.unknown, "bar") && !strstr(r.unknown, "target_c"));
	EXPECT(s.core.target_dC == 270 && s.core.fan_count == d.core.fan_count && s.manual_default_s == 14400 && s.manual_max_s == 14400);
}

static void t_set_migrate(void)
{
	const char *j0 = "{\"version\":0,\"target_dC\":260,\"critical_dC\":390,\"fans\":6,\"manual_minutes\":45}";
	const char *jn = "{\"target_dC\":270}";      /* no version key = v0 */
	app_settings_t s; settings_report_t r;
	EXPECT(settings_parse(j0, strlen(j0), &s, &r) == 0);
	EXPECT(s.core.target_dC == 260 && s.core.critical_dC == 390 && s.core.fan_count == 6 && s.manual_default_s == 2700);
	EXPECT(s.schema_version == SETTINGS_SCHEMA_VERSION && !r.unknown[0]);
	EXPECT(settings_parse(jn, strlen(jn), &s, &r) == 0 && s.core.target_dC == 270);
}

static void t_set_newer(void)
{
	/* Fix 3: schema 2 is current now, so "newer" means 3 (legacy key `version` or the v2 key `schema_version`) */
	app_settings_t s; settings_report_t r; const char *j = "{\"version\":3,\"target_c\":26}";
	EXPECT(settings_parse(j, strlen(j), &s, &r) < 0);
	EXPECT(strstr(r.err, "newer") != NULL);
	{ const char *j2 = "{\"schema_version\":3,\"target_c\":26}";
	  EXPECT(settings_parse(j2, strlen(j2), &s, &r) < 0 && strstr(r.err, "newer") != NULL); }
	write_text("settings.json", j);                                        /* a newer file on disk: keep running on defaults/.bak */
	EXPECT(settings_load(tdir, &s, &r) == SET_SRC_DEFAULTS);
}

static void t_set_atomic_crash(void)
{
	app_settings_t a, b, l; settings_report_t r;
	settings_defaults(&a); a.core.target_dC = 260; a.revision = 1;
	EXPECT(settings_save(tdir, &a) == 0);
	b = a; b.core.target_dC = 280; b.revision = 2;
	settings_test_crash_after_tmp = 1;
	EXPECT(settings_save(tdir, &b) < 0);                                   /* "power loss" right after the temp write */
	EXPECT(settings_test_crash_after_tmp == 0);
	EXPECT(exists("settings.json.tmp"));
	EXPECT(settings_load(tdir, &l, &r) == SET_SRC_FILE && l.core.target_dC == 260 && l.revision == 1);   /* old file survived */
	EXPECT(settings_save(tdir, &b) == 0);
	EXPECT(settings_load(tdir, &l, &r) == SET_SRC_FILE && l.core.target_dC == 280 && l.revision == 2);
	EXPECT(!exists("settings.json.tmp"));
	b.core.critical_dC = b.core.target_dC;                                 /* invalid settings are never written */
	EXPECT(settings_save(tdir, &b) < 0);
	EXPECT(settings_load(tdir, &l, &r) == SET_SRC_FILE && l.revision == 2);
}

static void t_set_bak_and_corrupt(void)
{
	app_settings_t a, l; settings_report_t r;
	settings_defaults(&a);
	a.revision = 1; a.core.target_dC = 260; EXPECT(settings_save(tdir, &a) == 0);
	a.revision = 2; a.core.target_dC = 270; EXPECT(settings_save(tdir, &a) == 0);
	EXPECT(exists("settings.json.bak"));
	write_text("settings.json", "{\"version\":1,\"target_c\":");           /* truncated main */
	EXPECT(settings_load(tdir, &l, &r) == SET_SRC_BAK && l.revision == 1 && l.core.target_dC == 260 && r.origin == SET_SRC_BAK);
	a.revision = 3; a.core.target_dC = 280; EXPECT(settings_save(tdir, &a) == 0);   /* saving over a corrupt main must keep the good .bak */
	write_text("settings.json", "garbage");
	EXPECT(settings_load(tdir, &l, &r) == SET_SRC_BAK && l.revision == 1);
	write_text("settings.json.bak", "garbage too");
	EXPECT(settings_load(tdir, &l, &r) == SET_SRC_DEFAULTS && l.revision == 0 && l.core.target_dC == 250 && r.err[0]);
	EXPECT(settings_load("/nonexistent_dir_x", &l, &r) == SET_SRC_DEFAULTS);
}

static void t_set_revision(void)
{
	app_settings_t a, l; settings_report_t r; const char *j = "{\"revision\":9}";
	EXPECT(settings_parse(j, strlen(j), &a, &r) == 0 && a.revision == 9);
	for (int i = 0; i < 3; i++) {                                          /* the caller's pattern: rev+1 on every accepted change */
		settings_load(tdir, &l, &r);
		l.revision++;
		EXPECT(settings_save(tdir, &l) == 0);
	}
	settings_load(tdir, &l, &r);
	EXPECT(l.revision == 3);
}


/* ================= settings schema v2 (Fix 3) ================= */

static int jparse(const char *j, app_settings_t *o, settings_report_t *r) { return settings_parse(j, strlen(j), o, r); }
static int jput(const app_settings_t *cur, const char *j, app_settings_t *o, settings_report_t *r) { return settings_put(cur, j, strlen(j), o, r); }

static void base7(app_settings_t *s) { settings_defaults(s); s->revision = 7; }

static void t_v2_defaults(void)
{
	app_settings_t d; char a[8192]; unsigned inst = 0;
	settings_defaults(&d);
	EXPECT(d.schema_version == 2 && SETTINGS_SCHEMA_VERSION == 2 && d.core.use_fan_cfg);
	for (unsigned i = 0; i < CORE_MAX_FANS; i++) inst += d.core.fan_cfg[i].installed;
	EXPECT(inst == 4 && d.core.fan_cfg[3].installed && !d.core.fan_cfg[4].installed && d.core.fan_cfg[0].role == CORE_FAN_TEMP);
	EXPECT(d.core.light_prog_count == 0 && d.fan_offset_dC[0] == 0);
	EXPECT(settings_to_json(&d, a, sizeof a) > 0 && strstr(a, "\"fans\":[") && strstr(a, "\"light_prog\":[") && strstr(a, "\"schema_version\":2"));
	EXPECT(core_settings_validate(&d.core) == CORE_OK);
}

static void t_v2_16fans_roundtrip(void)
{
	char j[4096], a[8192], b[8192]; size_t n = 0; app_settings_t s, s2; settings_report_t r;
	n += (size_t)snprintf(j + n, sizeof j - n, "{\"fan_count\":16,\"fans\":[");
	for (int i = 1; i <= 16; i++)
		n += (size_t)snprintf(j + n, sizeof j - n, "%s{\"id\":%d,\"installed\":true,\"role\":\"%s\",\"mode\":\"AUTO\",\"group\":%d,\"offset_c\":%.1f}", i > 1 ? "," : "",
		                      i, i % 3 == 0 ? "CYCLE" : "TEMP", i % 5, (i - 8) / 10.0);
	snprintf(j + n, sizeof j - n, "]}");
	EXPECT(jparse(j, &s, &r) == 0 && s.core.fan_count == 16 && s.core.use_fan_cfg && r.clamped[0] == 0);
	for (int i = 0; i < 16; i++) {
		EXPECT(s.core.fan_cfg[i].installed);
		EXPECT(s.core.fan_cfg[i].role == ((i + 1) % 3 == 0 ? CORE_FAN_CYCLE : CORE_FAN_TEMP));
		EXPECT(s.core.fan_cfg[i].group == (uint8_t)((i + 1) % 5));
		EXPECT(s.fan_offset_dC[i] == (i + 1 - 8));
	}
	EXPECT(settings_to_json(&s, a, sizeof a) > 0);
	EXPECT(jparse(a, &s2, &r) == 0 && settings_to_json(&s2, b, sizeof b) > 0 && !strcmp(a, b));
	EXPECT(memcmp(s.core.fan_cfg, s2.core.fan_cfg, sizeof s.core.fan_cfg) == 0 && memcmp(s.fan_offset_dC, s2.fan_offset_dC, sizeof s.fan_offset_dC) == 0);
	EXPECT(settings_save(tdir, &s) == 0);                                   /* and through the disk */
	{ app_settings_t l; settings_report_t r2; char c[8192];
	  EXPECT(settings_load(tdir, &l, &r2) == SET_SRC_FILE && settings_to_json(&l, c, sizeof c) > 0 && !strcmp(a, c)); }
}

static void t_v2_10_of_16(void)
{
	char j[2048], a[8192], b[8192]; size_t n = 0; app_settings_t s, s2; settings_report_t r; core_state_t st; core_outputs_t out; core_inputs_t in;
	unsigned inst = 0;
	n += (size_t)snprintf(j + n, sizeof j - n, "{\"fan_count\":16,\"fans\":[");
	for (int i = 1; i <= 16; i++)
		n += (size_t)snprintf(j + n, sizeof j - n, "%s{\"id\":%d,\"installed\":%s,\"role\":\"TEMP\"}", i > 1 ? "," : "", i, i <= 10 ? "true" : "false");
	snprintf(j + n, sizeof j - n, "]}");
	EXPECT(jparse(j, &s, &r) == 0);
	for (unsigned i = 0; i < 16; i++) inst += s.core.fan_cfg[i].installed;
	EXPECT(inst == 10 && s.core.fan_cfg[9].installed && !s.core.fan_cfg[10].installed);
	settings_to_json(&s, a, sizeof a);
	EXPECT(jparse(a, &s2, &r) == 0 && settings_to_json(&s2, b, sizeof b) > 0 && !strcmp(a, b));
	/* the core really sees only 10 fans: hot shed, every installed fan on, the 6 others stay off */
	memset(&in, 0, sizeof in); in.temp_dC = 300; in.temp_valid = true; in.time_valid = true; in.sump_ok = true; in.heater_hw_ok = true;
	core_state_init(&st);
	EXPECT(core_tick(&s.core, &in, &st, &out, 1000) == CORE_OK);
	EXPECT(out.fans_installed == 10 && out.fans_temp == 10 && out.fans_cycle == 0);
	for (unsigned i = 10; i < 16; i++) EXPECT(!out.fan[i]);
}

static void t_v2_zero_temp_fans(void)
{
	const char *j = "{\"fan_count\":6,\"fans\":[{\"id\":1,\"role\":\"CYCLE\"},{\"id\":2,\"role\":\"CYCLE\"},{\"id\":3,\"role\":\"CYCLE\"},"
	                "{\"id\":4,\"role\":\"CYCLE\"},{\"id\":5,\"installed\":true,\"role\":\"CYCLE\"},{\"id\":6,\"installed\":true,\"role\":\"cycle\"}]}";
	app_settings_t s; settings_report_t r; core_state_t st; core_outputs_t out; core_inputs_t in;
	EXPECT(jparse(j, &s, &r) == 0);
	for (unsigned i = 0; i < 6; i++) EXPECT(s.core.fan_cfg[i].role == CORE_FAN_CYCLE && s.core.fan_cfg[i].installed);
	memset(&in, 0, sizeof in); in.temp_dC = 250; in.temp_valid = true; in.time_valid = true; in.sump_ok = true; in.heater_hw_ok = true;
	core_state_init(&st);
	EXPECT(core_tick(&s.core, &in, &st, &out, 1000) == CORE_OK && out.fans_temp == 0 && out.fans_cycle == 6);   /* legal; the UI warns */
}

static void t_v2_no_installed(void)
{
	app_settings_t s, cur; settings_report_t r;
	EXPECT(jparse("{\"fan_count\":2,\"fans\":[{\"id\":1,\"installed\":false},{\"id\":2,\"installed\":false}]}", &s, &r) < 0 && strstr(r.err, "at least one fan"));
	base7(&cur);
	EXPECT(jput(&cur, "{\"base_version\":7,\"fans\":[{\"id\":1,\"installed\":false},{\"id\":2,\"installed\":false},{\"id\":3,\"installed\":false},{\"id\":4,\"installed\":false}]}", &s, &r) == SET_PUT_INVALID);
	EXPECT(strstr(r.err, "at least one fan") != NULL);
	/* a fan above fan_count may be installed in the file, it does not count */
	EXPECT(jparse("{\"fan_count\":1,\"fans\":[{\"id\":1,\"installed\":false}]}", &s, &r) < 0);
}

static void t_v2_bad_fan_entries(void)
{
	reject("{\"fans\":{\"id\":1}}");
	reject("{\"fans\":[1,2]}");
	reject("{\"fans\":[{\"installed\":true}]}");                                  /* no id */
	reject("{\"fans\":[{\"id\":\"1\"}]}");
	reject("{\"fans\":[{\"id\":0}]}");
	reject("{\"fans\":[{\"id\":17}]}");
	reject("{\"fans\":[{\"id\":1.5}]}");
	reject("{\"fans\":[{\"id\":5}]}");                                            /* above default fan_count 4 */
	reject("{\"fans\":[{\"id\":1},{\"id\":1}]}");                                 /* duplicate */
	reject("{\"fans\":[{\"id\":1,\"role\":\"BOTH\"}]}");                          /* bad role */
	reject("{\"fans\":[{\"id\":1,\"role\":1}]}");
	reject("{\"fans\":[{\"id\":1,\"mode\":\"ON\"}]}");                            /* bad mode */
	reject("{\"fans\":[{\"id\":1,\"mode\":true}]}");
	reject("{\"fans\":[{\"id\":1,\"installed\":1}]}");
	reject("{\"fans\":[{\"id\":1,\"group\":\"a\"}]}");
	reject("{\"fans\":[{\"id\":1,\"offset_c\":\"x\"}]}");
	reject("{\"fan_mode\":\"BOTH\"}");
	{ char j[1200]; size_t n = 0; n += (size_t)snprintf(j, sizeof j, "{\"fan_count\":16,\"fans\":[");
	  for (int i = 0; i < 17; i++) n += (size_t)snprintf(j + n, sizeof j - n, "%s{\"id\":%d}", i ? "," : "", (i % 16) + 1);
	  snprintf(j + n, sizeof j - n, "]}"); reject(j); }                           /* 17 entries */
}

static void t_v2_group_offset_clamp(void)
{
	const char *j = "{\"fans\":[{\"id\":1,\"group\":9,\"offset_c\":9},{\"id\":2,\"group\":-3,\"offset_c\":-9},{\"id\":3,\"group\":8,\"offset_c\":0.5}]}";
	app_settings_t s; settings_report_t r;
	EXPECT(jparse(j, &s, &r) == 0);                                              /* group out of range is CLAMPED (and reported), not rejected */
	EXPECT(s.core.fan_cfg[0].group == 8 && s.core.fan_cfg[1].group == 0 && s.core.fan_cfg[2].group == 8);
	EXPECT(s.fan_offset_dC[0] == 50 && s.fan_offset_dC[1] == -50 && s.fan_offset_dC[2] == 5);
	EXPECT(strstr(r.clamped, "fans[1].group") && strstr(r.clamped, "fans[2].group") && !strstr(r.clamped, "fans[3].group"));
	EXPECT(strstr(r.clamped, "fans[1].offset_c") && strstr(r.clamped, "fans[2].offset_c"));
	EXPECT(core_settings_validate(&s.core) == CORE_OK);
}

static void t_put_partial_keeps_rest(void)
{
	app_settings_t cur, out, p; settings_report_t r; char a[8192], b[8192];
	base7(&cur);
	cur.core.target_dC = 270; cur.core.critical_dC = 400; cur.core.cycle_on_ms = 90000; cur.core.pad_enable = true; cur.manual_default_s = 7200; cur.manual_max_s = 7200;
	cur.core.fan_cfg[1].role = CORE_FAN_CYCLE; cur.core.fan_cfg[2].group = 3;
	cur.core.light_count = 1; cur.core.light[0].on_min = 300; cur.core.light[0].off_min = 1100;
	cur.core.use_age_curve = true; cur.core.curve_count = 2; cur.core.curve[0] = (core_curve_pt_t){ 0, 330 }; cur.core.curve[1] = (core_curve_pt_t){ 28, 240 };
	EXPECT(jput(&cur, "{\"base_version\":7,\"target_c\":26.5}", &out, &r) == SET_PUT_OK);       /* the 6.2 API example, now safe */
	EXPECT(out.core.target_dC == 265 && out.revision == 8);
	EXPECT(out.core.critical_dC == 400 && out.core.cycle_on_ms == 90000 && out.core.pad_enable && out.manual_max_s == 7200);
	EXPECT(out.core.fan_cfg[1].role == CORE_FAN_CYCLE && out.core.fan_cfg[2].group == 3);
	EXPECT(out.core.light_count == 1 && out.core.light[0].on_min == 300 && out.core.curve_count == 2 && out.core.curve[1].target_dC == 240);
	{ app_settings_t x = out; x.core.target_dC = cur.core.target_dC; x.revision = cur.revision;       /* nothing else differs at all */
	  settings_to_json(&x, a, sizeof a); settings_to_json(&cur, b, sizeof b); EXPECT(!strcmp(a, b)); }
	/* the same change through the old parser would have reset everything (documented, file path only) */
	EXPECT(jparse("{\"target_c\":26.5}", &p, &r) == 0 && p.core.critical_dC == 380 && !p.core.pad_enable);
}

static void t_put_needs_base(void)
{
	app_settings_t cur, out; settings_report_t r;
	base7(&cur); out = cur; out.core.target_dC = 111;
	EXPECT(jput(&cur, "{\"target_c\":26.5}", &out, &r) == SET_PUT_NO_BASE && strstr(r.err, "base_version") && out.core.target_dC == 111);
	EXPECT(jput(&cur, "{}", &out, &r) == SET_PUT_NO_BASE);
	EXPECT(jput(&cur, "{\"base_version\":\"7\",\"target_c\":26}", &out, &r) == SET_PUT_INVALID);
	EXPECT(jput(&cur, "{\"base_version\":-1}", &out, &r) == SET_PUT_INVALID);
	EXPECT(jput(&cur, "{\"base_version\":7.5}", &out, &r) == SET_PUT_INVALID);
	EXPECT(jput(&cur, "[1]", &out, &r) == SET_PUT_INVALID);
	EXPECT(jput(&cur, "{nope", &out, &r) == SET_PUT_INVALID);
	EXPECT(jput(&cur, "", &out, &r) == SET_PUT_INVALID);
	EXPECT(out.core.target_dC == 111);                                                                 /* never touched on error */
}

static void t_put_stale_base(void)
{
	app_settings_t cur, out; settings_report_t r;
	base7(&cur); out = cur; out.core.target_dC = 111;
	EXPECT(jput(&cur, "{\"base_version\":6,\"target_c\":26.5}", &out, &r) == SET_PUT_STALE);
	EXPECT(strstr(r.err, "stale") && strstr(r.err, "sent 6") && strstr(r.err, "current 7") && out.core.target_dC == 111);
	EXPECT(jput(&cur, "{\"base_version\":8,\"target_c\":26.5}", &out, &r) == SET_PUT_STALE);       /* newer than current is stale too */
	EXPECT(jput(&cur, "{\"base_version\":0,\"target_c\":26.5}", &out, &r) == SET_PUT_STALE);
	EXPECT(jput(&cur, "{\"base_version\":7,\"target_c\":26.5}", &out, &r) == SET_PUT_OK && out.revision == 8);
	cur = out;                                                                                         /* the same document again is now stale */
	EXPECT(jput(&cur, "{\"base_version\":7,\"target_c\":28}", &out, &r) == SET_PUT_STALE && cur.core.target_dC == 265);
	EXPECT(jput(&cur, "{\"base_version\":8,\"target_c\":28}", &out, &r) == SET_PUT_OK && out.revision == 9 && out.core.target_dC == 280);
}

static void t_put_version_aliases(void)
{
	app_settings_t cur, out; settings_report_t r; char a[8192], doc[9000];
	base7(&cur);
	EXPECT(jput(&cur, "{\"version\":7,\"target_c\":26}", &out, &r) == SET_PUT_OK && out.revision == 8);            /* contract name */
	EXPECT(jput(&cur, "{\"revision\":7,\"target_c\":26}", &out, &r) == SET_PUT_OK && out.revision == 8);           /* old name */
	EXPECT(jput(&cur, "{\"base_version\":7,\"version\":7,\"revision\":7,\"target_c\":26}", &out, &r) == SET_PUT_OK);
	EXPECT(jput(&cur, "{\"base_version\":7,\"version\":6}", &out, &r) == SET_PUT_INVALID && strstr(r.err, "differ"));
	EXPECT(jput(&cur, "{\"version\":7,\"revision\":8}", &out, &r) == SET_PUT_INVALID);
	/* GET -> edit -> PUT of the complete document works as is (it carries schema_version, version, revision) */
	settings_to_json(&cur, a, sizeof a);
	EXPECT(strstr(a, "\"version\":7") && strstr(a, "\"revision\":7") && strstr(a, "\"schema_version\":2"));
	snprintf(doc, sizeof doc, "%s", a);
	EXPECT(jput(&cur, doc, &out, &r) == SET_PUT_OK && out.revision == 8 && r.clamped[0] == 0 && r.unknown[0] == 0);
	EXPECT(jput(&cur, "{\"base_version\":7,\"schema_version\":1,\"target_c\":26}", &out, &r) == SET_PUT_INVALID);   /* a change is schema 2 */
	EXPECT(jput(&cur, "{\"base_version\":7,\"schema_version\":3,\"target_c\":26}", &out, &r) == SET_PUT_INVALID && strstr(r.err, "newer"));
	EXPECT(jput(&cur, "{\"base_version\":7,\"schema_version\":2,\"target_c\":26}", &out, &r) == SET_PUT_OK);
}

static void t_put_fans_merge(void)
{
	app_settings_t cur, out; settings_report_t r;
	base7(&cur); cur.core.fan_cfg[0].group = 2; cur.core.fan_cfg[1].role = CORE_FAN_CYCLE; cur.fan_offset_dC[3] = -10;
	EXPECT(jput(&cur, "{\"base_version\":7,\"fans\":[{\"id\":3,\"installed\":false}]}", &out, &r) == SET_PUT_OK);
	EXPECT(!out.core.fan_cfg[2].installed && out.core.fan_cfg[0].installed && out.core.fan_cfg[1].installed && out.core.fan_cfg[3].installed);
	EXPECT(out.core.fan_cfg[0].group == 2 && out.core.fan_cfg[1].role == CORE_FAN_CYCLE && out.fan_offset_dC[3] == -10);   /* others untouched */
	EXPECT(jput(&cur, "{\"base_version\":7,\"fans\":[{\"id\":1,\"role\":\"cycle\"}]}", &out, &r) == SET_PUT_OK);
	EXPECT(out.core.fan_cfg[0].role == CORE_FAN_CYCLE && out.core.fan_cfg[0].group == 2 && out.core.fan_cfg[0].installed);   /* keys of an entry merge too */
	EXPECT(jput(&cur, "{\"base_version\":7,\"fans\":[]}", &out, &r) == SET_PUT_OK && out.core.fan_cfg[0].group == 2);          /* empty list = no change */
	EXPECT(jput(&cur, "{\"base_version\":7,\"fans\":[{\"id\":9}]}", &out, &r) == SET_PUT_INVALID && strstr(r.err, "fan_count"));
	/* fan_mode alone: shortcut for the role of every installed fan */
	EXPECT(jput(&cur, "{\"base_version\":7,\"fan_mode\":\"cycle\"}", &out, &r) == SET_PUT_OK);
	for (unsigned i = 0; i < 4; i++) EXPECT(out.core.fan_cfg[i].role == CORE_FAN_CYCLE);
}

static void t_put_fan_count_change(void)
{
	app_settings_t cur, out; settings_report_t r;
	base7(&cur); cur.core.fan_cfg[1].group = 4;
	EXPECT(jput(&cur, "{\"base_version\":7,\"fan_count\":7}", &out, &r) == SET_PUT_OK);                   /* simple client: new slots installed */
	for (unsigned i = 0; i < 7; i++) EXPECT(out.core.fan_cfg[i].installed);
	EXPECT(!out.core.fan_cfg[7].installed && out.core.fan_cfg[1].group == 4);
	EXPECT(jput(&cur, "{\"base_version\":7,\"fan_count\":7,\"fans\":[{\"id\":5},{\"id\":6,\"installed\":true}]}", &out, &r) == SET_PUT_OK);
	EXPECT(!out.core.fan_cfg[4].installed && out.core.fan_cfg[5].installed && !out.core.fan_cfg[6].installed);   /* explicit list: nothing installed by accident */
	{ app_settings_t big; settings_report_t r2;
	  EXPECT(jput(&cur, "{\"base_version\":7,\"fan_count\":7}", &big, &r2) == SET_PUT_OK);
	  big.revision = 7;
	  EXPECT(jput(&big, "{\"base_version\":7,\"fan_count\":3}", &out, &r) == SET_PUT_OK);                  /* shrink clears the removed slots */
	  for (unsigned i = 3; i < 16; i++) EXPECT(!out.core.fan_cfg[i].installed && out.fan_offset_dC[i] == 0);
	  EXPECT(out.core.fan_count == 3 && core_settings_validate(&out.core) == CORE_OK); }
	EXPECT(jput(&cur, "{\"base_version\":7,\"fan_count\":2,\"cycle_hot_fans\":4}", &out, &r) == SET_PUT_OK && out.core.cycle_hot_fans == 2 && strstr(r.clamped, "cycle_hot_fans"));
}

static void t_put_invalid_untouched(void)
{
	app_settings_t cur, out; settings_report_t r;
	base7(&cur); out = cur; out.core.target_dC = 111;
	EXPECT(jput(&cur, "{\"base_version\":7,\"target_c\":30,\"critical_c\":25}", &out, &r) == SET_PUT_INVALID && strstr(r.err, "critical_c"));
	EXPECT(jput(&cur, "{\"base_version\":7,\"fans\":[{\"id\":1,\"role\":\"BOTH\"}]}", &out, &r) == SET_PUT_INVALID);
	EXPECT(jput(&cur, "{\"base_version\":7,\"light_prog\":[{\"from_day\":5,\"on_min\":1,\"off_min\":2},{\"from_day\":2,\"on_min\":1,\"off_min\":2}]}", &out, &r) == SET_PUT_INVALID);
	EXPECT(out.core.target_dC == 111);
	EXPECT(cur.core.target_dC == 250 && cur.revision == 7);                                                 /* the running settings are const */
	EXPECT(jput(&cur, "{\"base_version\":7,\"cycle_on_s\":0,\"bogus\":1}", &out, &r) == SET_PUT_OK && out.core.cycle_on_ms == 1000);
	EXPECT(strstr(r.clamped, "cycle_on_s") && strstr(r.unknown, "bogus") && !strstr(r.unknown, "base_version"));
}

static void t_v2_migrate_v1(void)
{
	app_settings_t s; settings_report_t r; char a[8192];
	const char *v1 = "{\"version\":1,\"revision\":5,\"fan_count\":6,\"fan_mode\":\"cycle\",\"target_c\":27,\"lights\":[{\"on_min\":360,\"off_min\":1200}]}";
	EXPECT(jparse(v1, &s, &r) == 0);
	EXPECT(s.schema_version == 2 && s.revision == 5 && s.core.fan_count == 6 && s.core.use_fan_cfg && !r.unknown[0]);
	for (unsigned i = 0; i < 6; i++) EXPECT(s.core.fan_cfg[i].installed && s.core.fan_cfg[i].role == CORE_FAN_CYCLE && s.core.fan_cfg[i].ctl == CORE_CTL_AUTO && s.core.fan_cfg[i].group == 0);
	for (unsigned i = 6; i < 16; i++) EXPECT(!s.core.fan_cfg[i].installed);
	EXPECT(s.core.target_dC == 270 && s.core.light_count == 1 && s.core.light_prog_count == 0);
	settings_to_json(&s, a, sizeof a);                                                                      /* migrated file is written as v2 */
	EXPECT(strstr(a, "\"schema_version\":2") && strstr(a, "\"version\":5") && strstr(a, "\"id\":6,\"installed\":true,\"role\":\"CYCLE\""));
	{ const char *v1t = "{\"version\":1,\"revision\":2,\"fan_count\":3}";                                  /* v1 without fan_mode: default temp */
	  EXPECT(jparse(v1t, &s, &r) == 0 && s.core.fan_cfg[2].installed && s.core.fan_cfg[2].role == CORE_FAN_TEMP && !s.core.fan_cfg[3].installed); }
	{ const char *v0 = "{\"target_dC\":260,\"fans\":5,\"fan_mode\":\"temp\"}";                              /* v0 -> v1 -> v2 in one load */
	  EXPECT(jparse(v0, &s, &r) == 0 && s.core.fan_count == 5 && s.core.fan_cfg[4].installed && !s.core.fan_cfg[5].installed && s.core.target_dC == 260); }
	write_text("settings.json", v1);                                                                        /* from disk, then saved back */
	{ app_settings_t l; settings_report_t r2;
	  EXPECT(settings_load(tdir, &l, &r2) == SET_SRC_FILE && l.core.fan_cfg[5].role == CORE_FAN_CYCLE);
	  EXPECT(settings_save(tdir, &l) == 0 && settings_load(tdir, &s, &r2) == SET_SRC_FILE && s.revision == 5 && s.core.fan_cfg[5].installed); }
}

static void t_v2_light_prog(void)
{
	const char *j = "{\"light_prog\":[{\"from_day\":0,\"on_min\":0,\"off_min\":1380},{\"from_day\":7,\"on_min\":300,\"off_min\":1260},"
	                "{\"from_day\":7,\"on_min\":1300,\"off_min\":1400},{\"from_day\":28,\"on_min\":360,\"off_min\":1200}]}";
	app_settings_t s, s2, cur; settings_report_t r; char a[8192], b[8192]; core_state_t st; core_outputs_t out; core_inputs_t in;
	EXPECT(jparse(j, &s, &r) == 0 && s.core.light_prog_count == 4 && s.core.light_prog[3].from_day == 28 && s.core.light_prog[2].on_min == 1300);
	settings_to_json(&s, a, sizeof a);
	EXPECT(strstr(a, "\"light_prog\":[{\"from_day\":0") != NULL);
	EXPECT(jparse(a, &s2, &r) == 0 && settings_to_json(&s2, b, sizeof b) > 0 && !strcmp(a, b) && s2.core.light_prog_count == 4);
	/* the core uses it: day 10 -> the day-7 set (05:00-21:00 and 21:40-23:20) */
	memset(&in, 0, sizeof in); in.temp_dC = 250; in.temp_valid = true; in.time_valid = true; in.sump_ok = true; in.heater_hw_ok = true; in.age_days = 10; in.minute_of_day = 600;
	core_state_init(&st);
	EXPECT(core_tick(&s.core, &in, &st, &out, 1000) == CORE_OK && out.light);
	core_state_init(&st); in.minute_of_day = 200;
	EXPECT(core_tick(&s.core, &in, &st, &out, 1000) == CORE_OK && !out.light);
	/* rules: sorted (equal days allowed), max 24 rows, numbers clamped, strings rejected */
	reject("{\"light_prog\":[{\"from_day\":5,\"on_min\":1,\"off_min\":2},{\"from_day\":4,\"on_min\":1,\"off_min\":2}]}");
	reject("{\"light_prog\":[{\"from_day\":5,\"on_min\":1}]}");
	reject("{\"light_prog\":{\"from_day\":5}}");
	reject("{\"light_prog\":[{\"from_day\":\"5\",\"on_min\":1,\"off_min\":2}]}");
	{ char big[2400]; size_t n = 0; n += (size_t)snprintf(big, sizeof big, "{\"light_prog\":[");
	  for (int i = 0; i < 25; i++) n += (size_t)snprintf(big + n, sizeof big - n, "%s{\"from_day\":%d,\"on_min\":1,\"off_min\":2}", i ? "," : "", i);
	  snprintf(big + n, sizeof big - n, "]}"); reject(big);                                                  /* 25 rows */
	  n = 0; n += (size_t)snprintf(big, sizeof big, "{\"light_prog\":[");
	  for (int i = 0; i < 24; i++) n += (size_t)snprintf(big + n, sizeof big - n, "%s{\"from_day\":%d,\"on_min\":1,\"off_min\":2}", i ? "," : "", i);
	  snprintf(big + n, sizeof big - n, "]}"); EXPECT(jparse(big, &s, &r) == 0 && s.core.light_prog_count == 24); }   /* 24 rows ok */
	EXPECT(jparse("{\"light_prog\":[{\"from_day\":500,\"on_min\":2000,\"off_min\":-5}]}", &s, &r) == 0);
	EXPECT(s.core.light_prog[0].from_day == 120 && s.core.light_prog[0].on_min == 1439 && s.core.light_prog[0].off_min == 0);
	EXPECT(strstr(r.clamped, "light_prog[0].from_day") && strstr(r.clamped, "light_prog[0].on_min") && strstr(r.clamped, "light_prog[0].off_min"));
	/* PUT replaces the whole program; an absent key keeps it */
	base7(&cur); cur.core.light_prog_count = 1; cur.core.light_prog[0] = (core_light_prog_t){ 0, 10, 20 };
	EXPECT(jput(&cur, "{\"base_version\":7,\"target_c\":26}", &s, &r) == SET_PUT_OK && s.core.light_prog_count == 1 && s.core.light_prog[0].on_min == 10);
	EXPECT(jput(&cur, "{\"base_version\":7,\"light_prog\":[]}", &s, &r) == SET_PUT_OK && s.core.light_prog_count == 0);
}

static void t_v2_names_version_revision(void)
{
	app_settings_t s, d; settings_report_t r; char a[8192];
	settings_defaults(&d); d.revision = 12;
	settings_to_json(&d, a, sizeof a);
	EXPECT(strstr(a, "\"schema_version\":2") && strstr(a, "\"version\":12") && strstr(a, "\"revision\":12"));       /* both names are written */
	EXPECT(jparse(a, &s, &r) == 0 && s.revision == 12);
	EXPECT(jparse("{\"schema_version\":2,\"version\":9}", &s, &r) == 0 && s.revision == 9);                        /* contract name only */
	EXPECT(jparse("{\"schema_version\":2,\"revision\":9}", &s, &r) == 0 && s.revision == 9);                        /* old name only */
	EXPECT(jparse("{\"schema_version\":2,\"version\":9,\"revision\":9}", &s, &r) == 0 && s.revision == 9);
	reject("{\"schema_version\":2,\"version\":9,\"revision\":10}");                                                  /* disagree */
	reject("{\"schema_version\":2,\"version\":-1}");
	reject("{\"schema_version\":\"2\"}");
	EXPECT(jparse("{\"version\":1,\"revision\":4}", &s, &r) == 0 && s.revision == 4 && s.schema_version == 2);       /* legacy: version is the schema */
}

static void t_v2_manual_not_restored(void)
{
	app_settings_t cur, out, l; settings_report_t r; char a[8192];
	base7(&cur);
	EXPECT(jput(&cur, "{\"base_version\":7,\"fans\":[{\"id\":2,\"mode\":\"MANUAL_OFF\"},{\"id\":3,\"mode\":\"manual_on\"}]}", &out, &r) == SET_PUT_OK);
	EXPECT(out.core.fan_cfg[1].ctl == CORE_CTL_MANUAL_OFF && out.core.fan_cfg[2].ctl == CORE_CTL_MANUAL_ON);      /* a live change is applied */
	settings_to_json(&out, a, sizeof a);
	EXPECT(strstr(a, "\"mode\":\"MANUAL_OFF\"") && strstr(a, "\"mode\":\"MANUAL_ON\""));
	EXPECT(jparse(a, &l, &r) == 0);                                                                                 /* but never restored from a file */
	for (unsigned i = 0; i < 4; i++) EXPECT(l.core.fan_cfg[i].ctl == CORE_CTL_AUTO);
	EXPECT(strstr(r.clamped, "fans[2].mode") && strstr(r.clamped, "fans[3].mode"));
	EXPECT(settings_save(tdir, &out) == 0 && settings_load(tdir, &l, &r) == SET_SRC_FILE);                         /* a reboot / SIGHUP: back to AUTO */
	for (unsigned i = 0; i < 4; i++) EXPECT(l.core.fan_cfg[i].ctl == CORE_CTL_AUTO);
	EXPECT(jput(&cur, "{\"base_version\":7,\"fans\":[{\"id\":2,\"mode\":\"AUTO\"}]}", &out, &r) == SET_PUT_OK && out.core.fan_cfg[1].ctl == CORE_CTL_AUTO);
}

static void t_v2_file_empty_and_missing_fans(void)
{
	app_settings_t s, d; settings_report_t r; char a[8192], b[8192];
	settings_defaults(&d);
	EXPECT(jparse("{\"schema_version\":2,\"fan_count\":6}", &s, &r) == 0);                                          /* v2 file without fans[] */
	for (unsigned i = 0; i < 6; i++) EXPECT(s.core.fan_cfg[i].installed && s.core.fan_cfg[i].role == CORE_FAN_TEMP);
	EXPECT(!s.core.fan_cfg[6].installed && s.core.use_fan_cfg);
	EXPECT(jparse("{\"schema_version\":2,\"fan_mode\":\"cycle\"}", &s, &r) == 0);
	for (unsigned i = 0; i < 4; i++) EXPECT(s.core.fan_cfg[i].role == CORE_FAN_CYCLE);
	EXPECT(jparse("{\"schema_version\":2}", &s, &r) == 0);
	settings_to_json(&s, a, sizeof a); settings_to_json(&d, b, sizeof b);
	EXPECT(!strcmp(a, b));
}

/* ================= state ================= */

static persist_state_t sample_state(void)
{
	persist_state_t s; state_defaults(&s);
	s.mode = MODE_MANUAL; s.mode_source = SRC_LOCAL; s.mode_expiry_utc = fake_now + 600;
	s.n_ov = 2;
	s.ov[0] = (saved_override_t){ OUT_FAN, 0, true, SRC_LOCAL, fake_now + 300 };
	s.ov[1] = (saved_override_t){ OUT_PAD, 0, false, SRC_CLOUD, fake_now + 900 };
	s.batch_start_utc = fake_now - 5 * 86400; s.last_age_days = 5; s.revision = 7; s.boot_count = 3; s.clean_shutdown = true; s.lead_fan = 2;
	return s;
}

static void t_state_resume_auto(void)
{
	persist_state_t p, q;
	EXPECT(state_load(tdir, &p) == 2 && p.mode == MODE_AUTO && p.n_ov == 0 && p.boot_count == 0);   /* first boot: no file */
	p.boot_count = 1; p.revision = 4; p.batch_start_utc = fake_now - 86400;
	EXPECT(state_save(tdir, &p) == 0);
	EXPECT(state_load(tdir, &q) == 0 && q.mode == MODE_AUTO && q.boot_count == 1 && q.revision == 4 && q.batch_start_utc == p.batch_start_utc);
	EXPECT(state_prune_expired(&q, fake_now) == 0 && q.mode == MODE_AUTO);
}

static void t_state_roundtrip(void)
{
	persist_state_t p = sample_state(), q;
	EXPECT(state_save(tdir, &p) == 0);
	EXPECT(state_load(tdir, &q) == 0);
	EXPECT(q.mode == MODE_MANUAL && q.mode_source == SRC_LOCAL && q.mode_expiry_utc == p.mode_expiry_utc && q.n_ov == 2);
	EXPECT(q.ov[0].out == OUT_FAN && q.ov[0].on && q.ov[0].source == SRC_LOCAL && q.ov[0].expiry_utc == fake_now + 300);
	EXPECT(q.ov[1].out == OUT_PAD && !q.ov[1].on && q.ov[1].source == SRC_CLOUD);
	EXPECT(q.batch_start_utc == p.batch_start_utc && q.last_age_days == 5 && q.revision == 7 && q.boot_count == 3 && q.clean_shutdown && q.lead_fan == 2);
}

static void t_state_manual_valid(void)
{
	persist_state_t p = sample_state(), q;
	state_save(tdir, &p);
	state_load(tdir, &q);
	EXPECT(state_prune_expired(&q, fake_now + 100) == 0);                  /* downtime 100 s: still valid */
	EXPECT(q.mode == MODE_MANUAL && q.mode_expiry_utc - (fake_now + 100) == 500 && q.n_ov == 2);   /* caller computes remaining from the absolute expiry */
	EXPECT(state_prune_expired(&q, fake_now + 400) == 1 && q.n_ov == 1 && q.ov[0].out == OUT_PAD && q.mode == MODE_MANUAL);
}

static void t_state_manual_expired(void)
{
	persist_state_t p = sample_state(), q;
	state_save(tdir, &p);
	state_load(tdir, &q);
	EXPECT(state_prune_expired(&q, fake_now + 3600) == 2);                 /* downtime longer than everything */
	EXPECT(q.mode == MODE_AUTO && q.n_ov == 0 && q.mode_expiry_utc == 0);
	state_load(tdir, &q);                                                  /* only the overrides expired, mode time left: AUTO as well */
	q.mode_expiry_utc = fake_now + 5000; q.ov[0].expiry_utc = fake_now + 10; q.ov[1].expiry_utc = fake_now + 20;
	EXPECT(state_prune_expired(&q, fake_now + 200) == 2 && q.mode == MODE_AUTO);
}

static void t_state_v1_source_migration(void)
{
	persist_state_t q;
	write_text("state.json", "{\"version\":1,\"mode\":\"manual\",\"mode_source\":2,\"mode_expiry_utc\":2000000000,\"overrides\":[{\"out\":\"fan\",\"index\":0,\"on\":true,\"source\":3,\"expiry_utc\":2000000000}]}");
	EXPECT(state_load(tdir, &q) == 0);
	EXPECT(q.mode_source == SRC_ONLINE_WEB); /* v1 source 2 was CLOUD */
	EXPECT(q.n_ov == 1 && q.ov[0].source == SRC_UART_HMI); /* v1 source 3 was LOCAL */
	EXPECT(state_save(tdir, &q) == 0);
	EXPECT(state_load(tdir, &q) == 0 && q.mode_source == SRC_ONLINE_WEB && q.ov[0].source == SRC_UART_HMI);
}

static void t_state_corrupt(void)
{
	persist_state_t p = sample_state(), q;
	write_text("state.json", "{\"version\":1,\"mode\":");
	EXPECT(state_load(tdir, &q) == 2 && q.mode == MODE_AUTO && q.n_ov == 0);
	write_text("state.json", "{\"version\":1,\"mode\":\"manual\"}");        /* MANUAL without expiry = forever: never accepted */
	EXPECT(state_load(tdir, &q) == 0 && q.mode == MODE_AUTO);
	write_text("state.json", "{\"version\":99,\"mode\":\"manual\",\"mode_expiry_utc\":2000000000}");
	EXPECT(state_load(tdir, &q) == 2 && q.mode == MODE_AUTO);
	write_text("state.json", "{\"version\":1,\"overrides\":[{\"out\":\"fan\",\"index\":0,\"on\":true,\"source\":9,\"expiry_utc\":5}]}");
	EXPECT(state_load(tdir, &q) == 2);                                     /* out of range = corrupt, not clamped */
	state_save(tdir, &p); p.revision = 8; state_save(tdir, &p);
	write_text("state.json", "broken");
	EXPECT(state_load(tdir, &q) == 1 && q.revision == 7);                  /* .bak holds the previous good file */
	state_test_crash_after_tmp = 1;
	p.revision = 9;
	EXPECT(state_save(tdir, &p) < 0);                                      /* crash after temp write leaves the old file */
	EXPECT(state_load(tdir, &q) == 1 || q.revision <= 8);
	p.n_ov = 99;
	EXPECT(state_save(tdir, &p) < 0);
}

static void t_state_age(void)
{
	bool held = false; int64_t now = fake_now;
	EXPECT(compute_age_days(now - 10 * 86400 - 5, now, true, 3, &held) == 10 && !held);
	EXPECT(compute_age_days(now - 10 * 86400 - 5, now, false, 12, &held) == 12 && held);   /* clock not ok: hold, never jump */
	EXPECT(compute_age_days(now - 10 * 86400, now, false, 0, &held) == 0 && held);
	EXPECT(compute_age_days(now + 86400, now, true, 4, &held) == 0 && !held);              /* batch starts in the future */
	EXPECT(compute_age_days(0, now, true, 4, &held) == 0 && !held);                        /* no batch set */
	EXPECT(compute_age_days(now - 86399, now, true, 0, NULL) == 0);
	EXPECT(compute_age_days(now - 86400, now, true, 0, NULL) == 1);
}

/* ================= logstore ================= */

static bool use_sqlite;

static int open_ls(uint32_t max_bytes, uint8_t keep)
{
	logstore_cfg_t c = { tdir, use_sqlite, 30, max_bytes, keep };
	return logstore_open(&c);
}

static const char *want_backend(void)
{
#ifdef HAVE_SQLITE3
	return use_sqlite ? "sqlite" : "csv";
#else
	return "csv";
#endif
}

static void t_ls_seq(void)
{
	daemon_event_t ev[10]; int n;
	EXPECT(open_ls(0, 0) == 0 && !strcmp(logstore_backend_name(), want_backend()));
	EXPECT(logstore_last_seq() == 0);
	EXPECT(log_event(0, "BOOT", "started") == 1 && log_event(1, "WARN1", "w") == 2 && log_event(2, "ALM", "a") == 3);
	logstore_close();
	EXPECT(open_ls(0, 0) == 0 && logstore_last_seq() == 3);                 /* recovered from storage */
	EXPECT(log_event(3, "ERR", "after restart") == 4);
	n = log_events_since(0, 10, ev);
	EXPECT(n == 4 && ev[0].seq == 1 && ev[3].seq == 4 && ev[3].level == 3 && ev[3].utc == fake_now && !strcmp(ev[3].code, "ERR"));
	EXPECT(!strcmp(ev[0].text, "started"));
	logstore_close();
}

static void t_ls_paging(void)
{
	daemon_event_t ev[30]; char t[32];
	EXPECT(open_ls(0, 0) == 0);
	for (int i = 1; i <= 25; i++) { snprintf(t, sizeof t, "event %d", i); EXPECT(log_event(0, "E", t) == (uint64_t)i); }
	EXPECT(log_events_since(0, 10, ev) == 10 && ev[0].seq == 1 && ev[9].seq == 10);
	EXPECT(log_events_since(10, 10, ev) == 10 && ev[0].seq == 11 && ev[9].seq == 20);
	EXPECT(log_events_since(20, 10, ev) == 5 && ev[0].seq == 21 && ev[4].seq == 25 && !strcmp(ev[4].text, "event 25"));
	EXPECT(log_events_since(25, 10, ev) == 0);
	EXPECT(log_events_since(0, 0, ev) == 0);
	EXPECT(log_events_since(0, -1, ev) < 0 && log_events_since(0, 5, NULL) < 0);
	logstore_close();
	EXPECT(log_events_since(0, 5, ev) < 0 && log_event(0, "X", "closed") == 0);   /* closed store: safe no-ops */
}

static void t_ls_special(void)
{
	daemon_event_t ev[4];
	EXPECT(open_ls(0, 0) == 0);
	EXPECT(log_event(1, "BAD CODE!", "say \"hi\", ok") == 1);
	EXPECT(log_event(1, "NL", "line1\nline2") == 2);
	EXPECT(log_events_since(0, 4, ev) == 2);
	EXPECT(!strcmp(ev[0].code, "BAD_CODE_") && !strcmp(ev[0].text, "say \"hi\", ok"));
	EXPECT(!strncmp(ev[1].text, "line1", 5) && !strncmp(ev[1].text + 6, "line2", 5));
	logstore_close();
}

static int count_files(const char *base, int upto)
{
	char n[64]; int c = 0;
	for (int i = 0; i <= upto; i++) { if (i) snprintf(n, sizeof n, "%s.%d", base, i); else snprintf(n, sizeof n, "%s", base); if (exists(n)) c++; }
	return c;
}

static void t_ls_rotation(void)       /* CSV only */
{
	daemon_event_t ev[200]; int n; log_sample_t s = { 0 };
	EXPECT(open_ls(400, 3) == 0 && !strcmp(logstore_backend_name(), "csv"));
	for (int i = 1; i <= 60; i++) EXPECT(log_event(0, "ROT", "rotation test event with some padding") == (uint64_t)i);
	EXPECT(exists("events.csv") && exists("events.csv.1") && exists("events.csv.2") && !exists("events.csv.3"));
	EXPECT(count_files("events.csv", 6) == 3);                              /* never more than N files */
	n = log_events_since(0, 200, ev);
	EXPECT(n > 3 && n < 60 && ev[n - 1].seq == 60);
	for (int i = 1; i < n; i++) EXPECT(ev[i].seq == ev[i - 1].seq + 1);    /* ascending across files, no gaps in what is kept */
	for (int i = 0; i < 40; i++) { s.utc = fake_now + i; s.temp_c10 = 250; logstore_sample(&s); }
	EXPECT(count_files("samples.csv", 6) == 3);
	logstore_close();
	EXPECT(open_ls(400, 3) == 0 && logstore_last_seq() == 60 && log_event(0, "ROT", "x") == 61);
	logstore_close();
	char p[256]; FILE *f; char line[200];                                  /* every file starts with the header */
	fpath(p, "events.csv.1"); f = fopen(p, "r");
	EXPECT(f && fgets(line, sizeof line, f) && !strncmp(line, "seq,utc,level,code,text", 23));
	if (f) fclose(f);
}

static void t_ls_errors(void)         /* CSV only: a SQLite file stays writable after a rename */
{
	snprintf(tdir2, sizeof tdir2, "%s.gone", tdir);
	log_sample_t s = { fake_now, 250, 600, 3, 0, MODE_AUTO };
	EXPECT(open_ls(0, 0) == 0 && log_event(0, "A", "one") == 1);
	EXPECT(rename(tdir, tdir2) == 0);                                      /* directory vanishes under the logger */
	EXPECT(log_event(0, "B", "lost") == 0 && logstore_write_errors() == 1);   /* counted, no crash, no block */
	EXPECT(logstore_sample(&s) < 0 && logstore_write_errors() == 2);
	EXPECT(logstore_last_seq() == 1);                                      /* seq not burned by a failed write */
	EXPECT(rename(tdir2, tdir) == 0);
	EXPECT(log_event(0, "C", "retry ok") == 2 && logstore_sample(&s) == 0);   /* next call retries */
	EXPECT(logstore_write_errors() == 2);
	logstore_close();
}

static void t_ls_retention(void)
{
	daemon_event_t ev[8]; log_sample_t s = { 0 };
	EXPECT(open_ls(200, 3) == 0);
	for (int i = 1; i <= 3; i++) log_event(0, "R", "old event");
	for (int i = 0; i < 20; i++) { s.utc = fake_now + i; logstore_sample(&s); }
	logstore_housekeeping(fake_now);                                       /* nothing old yet */
	EXPECT(log_events_since(0, 8, ev) == 3);
	if (!use_sqlite) EXPECT(exists("samples.csv.1"));
	logstore_housekeeping((int64_t)time(NULL) + 40 * 86400);              /* 40 days after now (file mtimes are real time), retention 30 */
	if (!use_sqlite) EXPECT(!exists("samples.csv.1") && !exists("samples.csv.2") && exists("samples.csv"));
	EXPECT(log_events_since(0, 8, ev) >= 1);                               /* the newest event is never removed */
	logstore_close();
	EXPECT(open_ls(200, 3) == 0 && log_event(0, "R", "after") == 4);       /* seq keeps counting after retention */
	logstore_close();
}

static void t_ls_fallback(void)
{
	daemon_event_t ev[4]; char p[256];
	if (use_sqlite) {                                                      /* make the DB file impossible to open */
		fpath(p, "poultry.db");
		EXPECT(mkdir(p, 0755) == 0);
	}
	EXPECT(open_ls(0, 0) == 0);
	EXPECT(!strcmp(logstore_backend_name(), "csv"));                       /* runtime fallback (or no SQLite compiled in) */
	if (use_sqlite) {
		EXPECT(log_events_since(0, 4, ev) == 1 && !strcmp(ev[0].code, "LOG_FALLBACK"));
		fpath(p, "poultry.db"); rmdir(p);
	}
	logstore_close();
	logstore_cfg_t bad = { "/proc/nonexistent/dir", false, 30, 0, 0 };
	EXPECT(logstore_open(&bad) < 0);                                       /* nothing works: error, not a crash */
	EXPECT(log_event(0, "X", "no store") == 0);
}


static void t_contract_e_adapter(void)
{
    char native[8192], err[160] = "";
    app_settings_t cur, next; settings_report_t rep;
    char doc[7000]; size_t used = 0;
    settings_defaults(&cur);
    used += (size_t)snprintf(doc + used, sizeof doc - used,
        "{\"base_version\":0,\"cycle\":{\"x_on_min\":5,\"y_off_min\":10,\"stagger_s\":20,\"hot_override_above_c\":34},"
        "\"temp\":{\"target_c\":27,\"age_curve\":[{\"day\":0,\"target_c\":33},{\"day\":14,\"target_c\":27}],\"step_c\":0.5,\"hysteresis_c\":0.3,\"min_on_s\":60,\"min_off_s\":60,\"start_delay_s\":15,\"rh_influence\":{\"on\":true,\"above_pct\":80,\"shift_c\":1.5}},"
        "\"flock_start_date\":\"2026-11-08\",\"humidity\":{\"rh_low_limit\":45,\"pad_rh_block\":80},"
        "\"pad\":{\"temp_limit_c\":30},\"heater\":{\"on_offset_c\":-2,\"off_offset_c\":0},"
        "\"feed\":{\"schedule\":[{\"time\":\"07:00\",\"secs\":60}]},\"power\":{\"engine_stop_mode\":\"amf\"},"
        "\"lights\":{\"program\":[{\"from_day\":0,\"on_h\":6,\"off_h\":20}]},"
        "\"limits\":{\"critical_temp_c\":38,\"safe_min_c\":5,\"safe_max_c\":45,\"sensor_lost_s\":30},\"manual\":{\"default_expiry_min\":240},\"fans\":[");
    for (int i = 1; i <= 16; i++) {
        int n = snprintf(doc + used, sizeof doc - used,
            "%s{\"id\":%d,\"installed\":%s,\"role\":\"TEMP\",\"mode\":\"AUTO\",\"offset_c\":0}",
            i == 1 ? "" : ",", i, i == 1 ? "true" : "false");
        EXPECT(n > 0 && (size_t)n < sizeof doc - used); if (n > 0) used += (size_t)n;
    }
    snprintf(doc + used, sizeof doc - used, "]}");
    int n = settings_contract_e_to_native(doc, strlen(doc), native, sizeof native, err, sizeof err);
    EXPECT(n > 0);
    if (n > 0) {
        memset(&rep, 0, sizeof rep);
        EXPECT(settings_put(&cur, native, (size_t)n, &next, &rep) == SET_PUT_OK);
        EXPECT(next.core.fan_count == 16 && next.core.fan_cfg[0].installed && !next.core.fan_cfg[1].installed);
        EXPECT(next.core.cycle_on_ms == 300000u && next.core.cycle_off_ms == 600000u && next.core.cycle_stagger_ms == 20000u);
        EXPECT(next.core.target_dC == 270 && next.core.use_age_curve && next.core.curve_count == 2);
        EXPECT(next.core.curve[1].age_days == 14 && next.core.curve[1].target_dC == 270);
        EXPECT(next.core.rh_enable && next.core.rh_high_dPct == 800 && next.core.rh_target_shift_dC == 15);
        EXPECT(next.core.light_prog_count == 1 && next.core.light_prog[0].on_min == 360 && next.core.light_prog[0].off_min == 1200);
        EXPECT(next.manual_default_s == 14400u && next.core.critical_dC == 380 && next.core.sensor_lost_ms == 30000u);
        EXPECT(!strcmp(next.flock_start_date,"2026-11-08") && !strcmp(next.engine_stop_mode,"amf"));
        EXPECT(next.safe_min_dC==50 && next.safe_max_dC==450);
        EXPECT(next.core.pad_abs_temp_enable && next.core.pad_temp_limit_dC==300);
        EXPECT(next.core.pad_dry_enable && next.core.pad_dry_rh_on_dPct==450 && next.core.pad_dry_rh_off_dPct==500);
        EXPECT(next.core.pad_rh_block_enable && next.core.pad_rh_block_dPct==800);
        EXPECT(next.core.heater_enable && next.core.heater_on_below_dC==20 && next.core.heater_off_below_dC==0);
        EXPECT(next.feed_schedule_count==1 && next.feed_schedule[0].minute_of_day==420 && next.feed_schedule[0].duration_s==60);
        int64_t flock_utc=0; EXPECT(settings_flock_date_to_utc(next.flock_start_date,330,&flock_utc)==0 && flock_utc>0);
        char roundtrip[8192]; EXPECT(settings_to_json(&next,roundtrip,sizeof roundtrip)>0);
        app_settings_t loaded; memset(&rep,0,sizeof rep); EXPECT(settings_parse(roundtrip,strlen(roundtrip),&loaded,&rep)==0);
        EXPECT(loaded.feed_schedule_count==1 && !strcmp(loaded.flock_start_date,"2026-11-08"));
    }
    const char *bad_date = "{\"base_version\":0,\"flock_start_date\":\"2026-02-30\"}";
    err[0] = 0;
    EXPECT(settings_contract_e_to_native(bad_date, strlen(bad_date), native, sizeof native, err, sizeof err) < 0);
    EXPECT(strstr(err, "flock_start_date") != NULL);
    const char *empty_date = "{\"base_version\":0,\"flock_start_date\":\"\"}";
    err[0] = 0;
    n = settings_contract_e_to_native(empty_date, strlen(empty_date), native, sizeof native, err, sizeof err);
    EXPECT(n > 0 && strstr(native, "\"flock_start_date\":\"\"") != NULL);
    const char *bad_feed_key = "{\"base_version\":0,\"feed\":{\"schedule\":[{\"time\":\"07:00\",\"secs\":60,\"ignore_me\":1}]}}";
    err[0] = 0;
    EXPECT(settings_contract_e_to_native(bad_feed_key, strlen(bad_feed_key), native, sizeof native, err, sizeof err) < 0);
    EXPECT(strstr(err, "ignore_me") != NULL);
    const char *bad_feed_time = "{\"base_version\":0,\"feed\":{\"schedule\":[{\"time\":\"7:00\",\"secs\":60}]}}";
    err[0] = 0;
    EXPECT(settings_contract_e_to_native(bad_feed_time, strlen(bad_feed_time), native, sizeof native, err, sizeof err) < 0);
    EXPECT(strstr(err, "HH:MM") != NULL);
    const char *bad_rh_low = "{\"base_version\":0,\"humidity\":{\"rh_low_limit\":98}}";
    err[0] = 0;
    EXPECT(settings_contract_e_to_native(bad_rh_low, strlen(bad_rh_low), native, sizeof native, err, sizeof err) < 0);
    EXPECT(strstr(err, "0..95") != NULL);
    const char *unsupported = "{\"base_version\":0,\"power\":{\"engine_stop_mode\":\"board\"}}";
    err[0] = 0;
    EXPECT(settings_contract_e_to_native(unsupported, strlen(unsupported), native, sizeof native, err, sizeof err) < 0);
    EXPECT(strstr(err, "power.engine_stop_mode") != NULL);
    const char *unknown = "{\"base_version\":0,\"temp\":{\"invented_field\":1}}";
    err[0] = 0;
    EXPECT(settings_contract_e_to_native(unknown, strlen(unknown), native, sizeof native, err, sizeof err) < 0);
    EXPECT(strstr(err, "invented_field") != NULL);
}

/* ================= runner ================= */

static void run_log_scenarios(bool sq)
{
	use_sqlite = sq;
	printf("-- logstore, requested backend: %s\n", sq ? "sqlite" : "csv");
	scenario("logstore: seq continues across restart", t_ls_seq);
	scenario("logstore: events_since paging + closed store", t_ls_paging);
	scenario("logstore: quoting and code cleaning", t_ls_special);
	scenario("logstore: retention keeps newest event and seq", t_ls_retention);
	if (!sq) {
		scenario("logstore: csv rotation keeps at most N files", t_ls_rotation);
		scenario("logstore: write errors counted, retry works", t_ls_errors);
	}
	scenario("logstore: fallback when sqlite cannot open", t_ls_fallback);
}

int run_storage_tests(void)
{
	int64_t (*saved)(void) = engine_utc_now;
	engine_utc_now = fake_clock;
	total_pass = total_fail = 0;
	scenario("json_out: nesting, escaping, overflow", t_json_out);
	scenario("settings: table defaults == core defaults", t_set_selfcheck);
	scenario("settings: defaults round trip", t_set_roundtrip);
	scenario("settings: curve and lights", t_set_curve_lights);
	scenario("settings: clamp reporting", t_set_clamp);
	scenario("settings: structural rejects", t_set_structural);
	scenario("settings: unknown and missing fields", t_set_unknown_missing);
	scenario("settings: migration v0 -> v1", t_set_migrate);
	scenario("settings: newer version refused", t_set_newer);
	scenario("settings: atomic save, crash after temp write", t_set_atomic_crash);
	scenario("settings: .bak fallback and corrupt files", t_set_bak_and_corrupt);
	scenario("settings: revision persists", t_set_revision);
	scenario("settings v2: defaults carry the fan block", t_v2_defaults);
	scenario("settings v2: 16 fans round trip (memory + disk)", t_v2_16fans_roundtrip);
	scenario("settings v2: 10 of 16 fans installed", t_v2_10_of_16);
	scenario("settings v2: zero TEMP fans accepted", t_v2_zero_temp_fans);
	scenario("settings v2: zero installed fans rejected", t_v2_no_installed);
	scenario("settings v2: bad role/mode/id/type rejected", t_v2_bad_fan_entries);
	scenario("settings v2: group and offset out of range clamped", t_v2_group_offset_clamp);
	scenario("settings v2: light program round trip + rules", t_v2_light_prog);
	scenario("settings v2: migration v1 -> v2 (and v0 -> v2)", t_v2_migrate_v1);
	scenario("settings v2: version / revision names", t_v2_names_version_revision);
	scenario("settings v2: MANUAL mode never restored from file", t_v2_manual_not_restored);
	scenario("settings v2: file without fans[] / fan_mode shortcut", t_v2_file_empty_and_missing_fans);
	scenario("settings put: partial PUT keeps all other fields", t_put_partial_keeps_rest);
	scenario("settings put: no base_version refused", t_put_needs_base);
	scenario("settings put: stale base_version -> STALE", t_put_stale_base);
	scenario("settings put: version / revision aliases", t_put_version_aliases);
	scenario("settings put: fans merge by id", t_put_fans_merge);
	scenario("settings put: fan_count grow / shrink", t_put_fan_count_change);
	scenario("settings put: invalid PUT leaves everything untouched", t_put_invalid_untouched);
	scenario("contract-E adapter: unit conversion, full fan block and explicit unsupported-field rejection", t_contract_e_adapter);
	scenario("state: first boot and AUTO resume", t_state_resume_auto);
	scenario("state: full round trip", t_state_roundtrip);
	scenario("state: manual still valid after reboot", t_state_manual_valid);
	scenario("state: manual expired during downtime", t_state_manual_expired);
	scenario("state: v1 source values migrate to contract source names", t_state_v1_source_migration);
	scenario("state: corrupt, forever-manual, newer, .bak", t_state_corrupt);
	scenario("state: age hold when clock not ok", t_state_age);
	run_log_scenarios(false);
#ifdef HAVE_SQLITE3
	run_log_scenarios(true);
#else
	printf("-- sqlite scenarios skipped (built without HAVE_SQLITE3)\n");
#endif
	engine_utc_now = saved;
	printf("storage tests: %d passed, %d failed\n", total_pass, total_fail);
	return total_fail;
}

#ifdef STORAGE_TEST_MAIN
int main(void) { return run_storage_tests() ? 1 : 0; }
#endif

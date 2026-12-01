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
	EXPECT(s.core.target_dC == 450 && s.core.fan_count == 8 && s.core.cycle_on_ms == 1000);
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
	EXPECT(s.core.target_dC == 270 && s.core.fan_count == d.core.fan_count && s.manual_default_s == 1800 && s.manual_max_s == 14400);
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
	app_settings_t s; settings_report_t r; const char *j = "{\"version\":2,\"target_c\":26}";
	EXPECT(settings_parse(j, strlen(j), &s, &r) < 0);
	EXPECT(strstr(r.err, "newer") != NULL);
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
	scenario("state: first boot and AUTO resume", t_state_resume_auto);
	scenario("state: full round trip", t_state_roundtrip);
	scenario("state: manual still valid after reboot", t_state_manual_valid);
	scenario("state: manual expired during downtime", t_state_manual_expired);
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

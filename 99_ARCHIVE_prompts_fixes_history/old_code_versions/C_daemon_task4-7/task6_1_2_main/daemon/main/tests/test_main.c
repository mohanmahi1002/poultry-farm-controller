#define _POSIX_C_SOURCE 200809L
/* poultryd Part 2 tests. Needs the stub HAL hooks (io_sim_*, clock_stub_*): see contract_assumptions.md. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "daemon.h"
#include "engine_time.h"
#include "logstore.h"
#include "io.h"
#include "hal_clock.h"
#ifndef SETTINGS_FILE
#define SETTINGS_FILE "settings.json"      /* ASSUMPTION: file name used by Part 1 settings_save */
#endif
extern int run_storage_tests(void) __attribute__((weak));

static int g_fail, g_pass;
static int64_t g_utc = 1800000000LL;
static uint32_t g_ms = 100000u;
static int64_t fake_utc(void) { return g_utc; }
static uint32_t fake_mono(void) { return g_ms; }
#define CHECK(name, cond) do { if (cond) { g_pass++; printf("PASS %s\n", name); } else { g_fail++; printf("FAIL %s  (line %d)\n", name, __LINE__); } } while (0)

static void wfile(const char *dir, const char *name, const char *text)
{
	char p[300]; FILE *f;
	snprintf(p, sizeof p, "%s/%s", dir, name);
	f = fopen(p, "w"); if (f) { fputs(text, f); fclose(f); }
}
static void new_dir(char *dir, size_t n)
{
	snprintf(dir, n, "/tmp/poultryd_t_XXXXXX");
	if (!mkdtemp(dir)) { perror("mkdtemp"); exit(2); }
}
static int count_code(const char *code)
{
	static daemon_event_t e[600]; int n = log_events_since(0, 600, e), k = 0;
	for (int i = 0; i < n; i++) if (!strcmp(e[i].code, code)) k++;
	return k;
}
static void log_start(const char *dir)
{
	logstore_cfg_t lc = { dir, false, 90, 1048576, 5 };
	logstore_open(&lc);
}

/* ---------- cmdq ---------- */
static daemon_cmd_t out_cmd(cmd_source_t s, bool on, uint32_t dur)
{
	daemon_cmd_t c; memset(&c, 0, sizeof c);
	c.type = CMD_SET_OUTPUT; c.source = s; c.out = OUT_FAN; c.index = 0; c.on = on; c.duration_s = dur;
	return c;
}
static void t_cmdq_precedence(void)
{
	int bad = 0; char e[80]; cmdq_t q; daemon_cmd_t c;
	for (int a = SRC_AUTO; a <= SRC_LOCAL; a++)
		for (int b = SRC_AUTO; b <= SRC_LOCAL; b++) {
			int rc;
			cmdq_init(&q, 1800, 14400, 4);
			c = out_cmd((cmd_source_t)a, true, 600);
			if (cmdq_submit(&q, &c, 1000, e, sizeof e) || cmdq_apply(&q, 1000) != 1) bad++;
			c = out_cmd((cmd_source_t)b, false, 600);
			rc = cmdq_submit(&q, &c, 1001, e, sizeof e);
			if ((b >= a) != (rc == DAEMON_OK)) bad++;
			if (b < a && rc != DAEMON_ERR_REJECTED) bad++;
		}
	CHECK("cmdq precedence matrix (4x4 set_output)", bad == 0);
	/* clear overrides: lower rejected, equal/higher ok */
	cmdq_init(&q, 1800, 14400, 4);
	c = out_cmd(SRC_CLOUD, true, 600); cmdq_submit(&q, &c, 1000, e, sizeof e); cmdq_apply(&q, 1000);
	memset(&c, 0, sizeof c); c.type = CMD_CLEAR_OVERRIDES; c.source = SRC_SCHEDULE;
	CHECK("cmdq clear by lower source rejected", cmdq_submit(&q, &c, 1001, e, sizeof e) == DAEMON_ERR_REJECTED);
	c.source = SRC_LOCAL;
	CHECK("cmdq clear by higher source ok", cmdq_submit(&q, &c, 1001, e, sizeof e) == DAEMON_OK);
	cmdq_apply(&q, 1001);
	CHECK("cmdq cleared -> AUTO, no overrides", q.mode == MODE_AUTO && q.n_ov == 0);
	/* mode precedence */
	memset(&c, 0, sizeof c); c.type = CMD_SET_MODE; c.mode = MODE_MANUAL; c.source = SRC_LOCAL;
	cmdq_submit(&q, &c, 2000, e, sizeof e); cmdq_apply(&q, 2000);
	c.mode = MODE_AUTO; c.source = SRC_CLOUD;
	CHECK("cmdq cloud cannot end local manual", cmdq_submit(&q, &c, 2001, e, sizeof e) == DAEMON_ERR_REJECTED);
	c.source = SRC_LOCAL;
	CHECK("cmdq local can end local manual", cmdq_submit(&q, &c, 2001, e, sizeof e) == DAEMON_OK);
	/* bad args */
	c = out_cmd(SRC_LOCAL, true, 0); c.index = 9;
	CHECK("cmdq bad fan index -> BADARG", cmdq_submit(&q, &c, 2002, e, sizeof e) == DAEMON_ERR_BADARG);
}
static void t_cmdq_expiry(void)
{
	cmdq_t q; char e[80]; daemon_cmd_t c; int before;
	cmdq_init(&q, 1800, 14400, 4);
	before = count_code("MANUAL_EXPIRED");
	c = out_cmd(SRC_LOCAL, true, 10);
	cmdq_submit(&q, &c, 5000, e, sizeof e); cmdq_apply(&q, 5000);
	cmdq_expire(&q, 5009);
	CHECK("cmdq manual active before expiry", q.mode == MODE_MANUAL);
	cmdq_expire(&q, 5010);
	CHECK("cmdq expiry returns to AUTO", q.mode == MODE_AUTO && q.n_ov == 0);
	CHECK("cmdq expiry logs one event", count_code("MANUAL_EXPIRED") == before + 1);
	c = out_cmd(SRC_LOCAL, true, 0);
	cmdq_submit(&q, &c, 6000, e, sizeof e); cmdq_apply(&q, 6000);
	CHECK("cmdq duration 0 -> default (never forever)", q.mode_expiry_utc == 6000 + 1800);
	c = out_cmd(SRC_LOCAL, true, 999999);
	cmdq_submit(&q, &c, 7000, e, sizeof e); cmdq_apply(&q, 7000);
	CHECK("cmdq duration clamped to max", q.mode_expiry_utc == 7000 + 14400);
	{ persist_state_t p; cmdq_t q2; state_defaults(&p); cmdq_export(&q, &p);
	  cmdq_init(&q2, 1800, 14400, 4); cmdq_import(&q2, &p, 7100);
	  CHECK("cmdq export/import keeps active override", q2.mode == MODE_MANUAL && q2.n_ov == 1 && q2.ov[0].expiry_utc == 7000 + 14400);
	  cmdq_init(&q2, 1800, 14400, 4); cmdq_import(&q2, &p, 7000 + 14400 + 1);
	  CHECK("cmdq import drops expired override", q2.mode == MODE_AUTO && q2.n_ov == 0); }
}
static void t_cmdq_overflow(void)
{
	cmdq_t q; char e[80]; int ok = 0, rc = 0; daemon_cmd_t c = out_cmd(SRC_LOCAL, true, 60);
	cmdq_init(&q, 1800, 14400, 4);
	for (int i = 0; i < CMDQ_RING; i++) if (cmdq_submit(&q, &c, 100, e, sizeof e) == DAEMON_OK) ok++;
	rc = cmdq_submit(&q, &c, 100, e, sizeof e);
	CHECK("cmdq ring accepts exactly CMDQ_RING", ok == CMDQ_RING);
	CHECK("cmdq overflow -> DAEMON_ERR_FULL", rc == DAEMON_ERR_FULL);
	cmdq_apply(&q, 100);
	CHECK("cmdq drains after apply", cmdq_submit(&q, &c, 101, e, sizeof e) == DAEMON_OK);
}
static void t_cmdq_safety(void)
{
	cmdq_t q; char e[80]; daemon_cmd_t c; core_outputs_t o; cmdq_safety_t sf; cmdq_mask_t m[CMDQ_MAX_MASKS]; int n;
	cmdq_init(&q, 1800, 14400, 4);
	c = out_cmd(SRC_LOCAL, false, 600); cmdq_submit(&q, &c, 10, e, sizeof e);       /* fan1 OFF */
	c.out = OUT_PAD; c.index = 0; c.on = true; cmdq_submit(&q, &c, 10, e, sizeof e);
	c.out = OUT_HEATER; cmdq_submit(&q, &c, 10, e, sizeof e);
	cmdq_apply(&q, 10);
	memset(&o, 0, sizeof o); memset(&sf, 0, sizeof sf);
	n = cmdq_resolve(&q, &o, &sf, m, CMDQ_MAX_MASKS);
	CHECK("safety: no hazard -> manual obeyed, no masks", n == 0 && !o.fan[0] && o.pad_pump && o.heater);
	memset(&o, 0, sizeof o); sf.crit_heat = true;
	n = cmdq_resolve(&q, &o, &sf, m, CMDQ_MAX_MASKS);
	CHECK("safety: critical heat forces fans ON, masks fan1", o.fan[0] && o.fan[3] && n >= 1 && !strcmp(m[0].reason, "critical_heat") && m[0].out == OUT_FAN);
	CHECK("safety: critical heat masks manual heater ON", !o.heater);
	memset(&o, 0, sizeof o); memset(&sf, 0, sizeof sf); sf.sump_low = true;
	n = cmdq_resolve(&q, &o, &sf, m, CMDQ_MAX_MASKS);
	{ int found = 0; for (int i = 0; i < n; i++) if (m[i].out == OUT_PAD && !strcmp(m[i].reason, "sump_low")) found = 1;
	  CHECK("safety: sump low forces pad OFF, reason reported", !o.pad_pump && found); }
	memset(&o, 0, sizeof o); memset(&sf, 0, sizeof sf); sf.heater_fault = true;
	n = cmdq_resolve(&q, &o, &sf, m, CMDQ_MAX_MASKS);
	{ int found = 0; for (int i = 0; i < n; i++) if (m[i].out == OUT_HEATER && !strcmp(m[i].reason, "heater_hw_fault")) found = 1;
	  CHECK("safety: heater hw fault forces heater OFF, reason reported", !o.heater && found); }
}

/* ---------- daemon fixture ---------- */
static const char *IO_MAP =
	"{\"channels\":{\"fan1\":{\"dir\":\"out\",\"safe\":1},\"fan2\":{\"dir\":\"out\",\"safe\":1},\"fan3\":{\"dir\":\"out\",\"safe\":1},"
	"\"fan4\":{\"dir\":\"out\",\"safe\":1},\"pad_pump\":{\"dir\":\"out\"},\"heater\":{\"dir\":\"out\"},\"light\":{\"dir\":\"out\"},"
	"\"sump_float\":{\"dir\":\"in\",\"init\":1},\"heater_hw_ok\":{\"dir\":\"in\",\"init\":1}}}";
static char g_dir[100];
static daemon_t *fixture(const char *script)
{
	daemon_cfg_t cfg; char err[200]; daemon_t *d;
	new_dir(g_dir, sizeof g_dir);
	wfile(g_dir, "io_map.json", IO_MAP); wfile(g_dir, "script.csv", script);
	cfg_defaults(&cfg, true);
	snprintf(cfg.data_dir, sizeof cfg.data_dir, "%s", g_dir); snprintf(cfg.log_dir, sizeof cfg.log_dir, "%s", g_dir);
	snprintf(cfg.io_map, sizeof cfg.io_map, "%s/io_map.json", g_dir);
	snprintf(cfg.vsensor_script, sizeof cfg.vsensor_script, "%s/script.csv", g_dir);
	snprintf(cfg.control_sensor, sizeof cfg.control_sensor, "sim1");
	daemon_sig_term = daemon_sig_hup = daemon_sig_usr1 = 0;
	g_utc = 1800000000LL; g_ms = 100000u;
	d = daemon_create(&cfg, err, sizeof err);
	if (!d) { printf("fixture failed: %s\n", err); exit(2); }
	return d;
}
static void run_s(daemon_t *d, int secs)
{
	for (int i = 0; i < secs; i++) { daemon_step(d, g_ms); g_utc++; g_ms += 1000; }
}
static bool all_fans(const daemon_status_t *s) { for (unsigned i = 0; i < s->fan_count; i++) if (!s->fan[i]) return false; return true; }
static void done(daemon_t *d) { daemon_shutdown(d); daemon_destroy(d); }

static void t_ramp(void)
{
	core_settings_t def; char sc[200]; daemon_t *d; const daemon_status_t *s;
	core_settings_default(&def);
	snprintf(sc, sizeof sc, "0,%.1f,60\n200,%.1f,60\n", (def.target_dC - 50) / 10.0, (def.critical_dC + 30) / 10.0);
	d = fixture(sc); s = daemon_status(d);
	run_s(d, 5);
	CHECK("ramp: cool start is NORMAL, no alarms", s->phase == CORE_PHASE_NORMAL && s->alarms == 0 && s->temp_valid);
	run_s(d, 200);
	CHECK("ramp: above critical -> CRITICAL phase + alarm", s->phase == CORE_PHASE_CRITICAL && (s->alarms & CORE_ALM_CRITICAL_HEAT));
	CHECK("ramp: critical -> all fans ON through io", all_fans(s) && io_sim_get(glue_io_handle(daemon_glue(d)), "fan1") && io_sim_get(glue_io_handle(daemon_glue(d)), "fan4"));
	CHECK("ramp: heater OFF in critical", !s->heater && !io_sim_get(glue_io_handle(daemon_glue(d)), "heater"));
	CHECK("ramp: healthy, watchdog kicked every tick", s->healthy && glue_wd_kicks(daemon_glue(d)) == s->ticks);
	done(d);
}
static void t_dropout(void)
{
	daemon_t *d = fixture("0,25.0,60\n20,25.0,60\n21,25.0,60,0\n"); const daemon_status_t *s = daemon_status(d); uint32_t k;
	run_s(d, 15);
	CHECK("dropout: valid before", s->temp_valid && s->phase == CORE_PHASE_NORMAL);
	run_s(d, 400);
	CHECK("dropout: temp invalid in status", !s->temp_valid);
	CHECK("dropout: SENSOR_LOST phase + alarm (fallback)", s->phase == CORE_PHASE_SENSOR_LOST && (s->alarms & CORE_ALM_SENSOR_LOST));
	CHECK("dropout: sensor reported invalid in JSON data", s->n_sensors == 1 && !s->sensors[0].valid);
	k = glue_wd_kicks(daemon_glue(d)); run_s(d, 3);
	CHECK("dropout: fallback is healthy, watchdog still kicked", glue_wd_kicks(daemon_glue(d)) == k + 3);
	done(d);
}
static void t_watchdog(void)
{
	daemon_t *d = fixture("0,25.0,60\n"); hal_glue_t *g = daemon_glue(d); uint32_t k;
	run_s(d, 3); k = glue_wd_kicks(g);
	io_sim_fail_writes(glue_io_handle(g), true);
	run_s(d, 3);
	CHECK("watchdog: NOT kicked on unhealthy ticks (io write failure)", glue_wd_kicks(g) == k && !daemon_status(d)->healthy);
	io_sim_fail_writes(glue_io_handle(g), false);
	run_s(d, 2);
	CHECK("watchdog: kicking resumes when healthy", glue_wd_kicks(g) == k + 2);
	done(d);
}
static void t_late(void)
{
	daemon_t *d = fixture("0,25.0,60\n"); uint64_t t0; int e0;
	run_s(d, 3);
	t0 = daemon_status(d)->ticks; e0 = count_code("TICK_LATE");
	g_ms += 5000; g_utc += 5;
	CHECK("late: tick runs", daemon_step(d, g_ms) == 1);
	CHECK("late: exactly one TICK_LATE event", count_code("TICK_LATE") == e0 + 1);
	CHECK("late: no burst (same instant is not due again)", daemon_step(d, g_ms) == 0 && daemon_step(d, g_ms + 500) == 0);
	CHECK("late: exactly one tick executed", daemon_status(d)->ticks == t0 + 1);
	CHECK("late: max lag tracked", daemon_status(d)->loop_lag_max_ms >= 4000);
	g_ms += 1000; CHECK("late: next tick after +1 s", daemon_step(d, g_ms) == 1);
	done(d);
}
static void t_sighup(void)
{
	daemon_t *d = fixture("0,25.0,60\n"); char err[200], before[1200], after[1200]; uint32_t rev; int e0;
	const char *good = "{\"manual_max_s\":7200,\"core\":{\"target_dC\":260}}";
	CHECK("sighup: put_settings ok", daemon_put_settings(d, good, strlen(good), SRC_LOCAL, err, sizeof err) == DAEMON_OK);
	rev = daemon_status(d)->revision; run_s(d, 2); rev = daemon_status(d)->revision;
	daemon_settings_json(d, before, sizeof before);
	wfile(g_dir, SETTINGS_FILE, "{ this is not json");
	wfile(g_dir, SETTINGS_FILE ".bak", "also broken");
	e0 = count_code("SETTINGS_RELOAD_FAIL");
	daemon_sig_hup = 1;
	CHECK("sighup: loop does not stop", daemon_poll_signals(d) == 0 && daemon_sig_hup == 0);
	daemon_settings_json(d, after, sizeof after); run_s(d, 1);
	CHECK("sighup: bad file keeps old settings", strcmp(before, after) == 0 && daemon_status(d)->revision == rev);
	CHECK("sighup: failure logged as event", count_code("SETTINGS_RELOAD_FAIL") == e0 + 1);
	wfile(g_dir, SETTINGS_FILE, "{\"revision\":42,\"manual_max_s\":3600,\"core\":{\"target_dC\":270}}");
	daemon_sig_hup = 1; daemon_poll_signals(d); run_s(d, 1);
	CHECK("sighup: good file is applied", daemon_status(d)->revision == 42);
	daemon_sig_term = 1;
	CHECK("sigterm: requests stop", daemon_poll_signals(d) == 1);
	{ hal_glue_t *g = daemon_glue(d); persist_state_t p;
	  io_sim_set(glue_io_handle(g), "pad_pump", true);
	  daemon_shutdown(d);
	  CHECK("shutdown: watchdog disarmed", glue_wd_disarmed(g));
	  CHECK("shutdown: outputs safe", !io_sim_get(glue_io_handle(g), "pad_pump") && io_sim_get(glue_io_handle(g), "fan1"));
	  CHECK("shutdown: state saved clean", state_load(g_dir, &p) == 0 && p.clean_shutdown);
	  daemon_destroy(d); }
	daemon_sig_term = 0;
}

/* ---------- API ---------- */
static int balanced(const char *s)
{
	int dep = 0; bool in = false;
	for (; *s; s++) {
		if (in) { if (*s == '\\') s++; else if (*s == '"') in = false; continue; }
		if (*s == '"') in = true; else if (*s == '{' || *s == '[') dep++; else if (*s == '}' || *s == ']') { if (--dep < 0) return 0; }
	}
	return dep == 0 && !in;
}
static void t_api(void)
{
	daemon_t *d = fixture("0,25.0,60\n"); char err[200], buf[4096]; daemon_cmd_t c; uint32_t rev; int n;
	run_s(d, 2); rev = daemon_status(d)->revision;
	{ const char *j = "{\"manual_max_s\":99999999,\"sample_interval_s\":1,\"core\":{\"target_dC\":270},\"bogus\":1}";
	  int rc = daemon_put_settings(d, j, strlen(j), SRC_LOCAL, err, sizeof err);
	  CHECK("api: put_settings with out-of-range values accepted", rc == DAEMON_OK);
	  CHECK("api: err text lists clamped fields", strstr(err, "manual_max_s") && strstr(err, "sample_interval_s"));
	  run_s(d, 1);
	  CHECK("api: revision incremented", daemon_status(d)->revision == rev + 1);
	  daemon_settings_json(d, buf, sizeof buf);
	  CHECK("api: settings json valid + clamped value stored", balanced(buf) && strstr(buf, "99999999") == NULL); }
	{ const char *bad = "{\"core\":{\"target_dC\":300,\"critical_dC\":250}}"; rev = daemon_status(d)->revision;
	  CHECK("api: invalid settings rejected (critical <= target)", daemon_put_settings(d, bad, strlen(bad), SRC_LOCAL, err, sizeof err) == DAEMON_ERR_SETTINGS && err[0]);
	  CHECK("api: garbage json rejected", daemon_put_settings(d, "{nope", 5, SRC_LOCAL, err, sizeof err) == DAEMON_ERR_SETTINGS);
	  run_s(d, 1);
	  CHECK("api: rejected put leaves revision alone", daemon_status(d)->revision == rev); }
	memset(&c, 0, sizeof c); c.type = CMD_SET_OUTPUT; c.source = SRC_LOCAL; c.out = OUT_FAN; c.index = 1; c.on = false; c.duration_s = 300;
	CHECK("api: local command accepted", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK);
	c.source = SRC_CLOUD; c.on = true;
	CHECK("api: cloud command rejected by precedence", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_ERR_REJECTED);
	run_s(d, 2);
	CHECK("api: status shows MANUAL + fan2 OFF", daemon_status(d)->mode == MODE_MANUAL && !daemon_status(d)->fan[1]);
	n = daemon_status_json(d, buf, sizeof buf);
	CHECK("api: status json valid, has key fields", n > 0 && balanced(buf) && strstr(buf, "\"mode\":\"manual\"") && strstr(buf, "\"age_held\"") && strstr(buf, "\"boot_count\"") && strstr(buf, "\"masks\""));
	n = daemon_health_json(d, buf, sizeof buf);
	CHECK("api: health json valid", n > 0 && balanced(buf) && strstr(buf, "\"version\"") && strstr(buf, "loop_lag_ms"));
	{ char big[8192]; uint64_t next = 0; int total = 0, pages = 0, ok = 1;
	  for (int i = 0; i < 7; i++) log_event(0, "TEST_EVT", "event with \"quotes\" and \\ backslash");
	  for (;;) {
		n = daemon_events_json(d, next, 3, big, sizeof big);
		if (n <= 0 || !balanced(big)) { ok = 0; break; }
		{ const char *p = big; int c2 = 0; while ((p = strstr(p, "\"seq\":"))) { c2++; p++; } total += c2; if (c2 > 3) ok = 0; }
		{ const char *q = strstr(big, "\"next_seq\":"); uint64_t ns = q ? strtoull(q + 11, NULL, 10) : 0; if (ns < next) ok = 0; if (ns == next) break; next = ns; }
		if (++pages > 100) { ok = 0; break; }
	  }
	  CHECK("api: events paging yields valid JSON and walks all events", ok && pages >= 3 && total >= 7);
	  CHECK("api: tiny buffer -> negative, no overflow", daemon_events_json(d, 0, 3, big, 10) < 0); }
	done(d);
}
static void t_age_clock(void)
{
	daemon_t *d = fixture("0,25.0,60\n"); const daemon_status_t *s = daemon_status(d);
	run_s(d, 2);
	clock_stub_set_ok(glue_clock_handle(daemon_glue(d)), false);
	run_s(d, 2);
	CHECK("clock bad -> age held flag + clock_ok false in status", s->age_held && !s->clock_ok);
	done(d);
}

int main(void)
{
	char dir[100];
	setenv("POULTRYD_QUIET", "1", 1);
	engine_utc_now = fake_utc; daemon_mono_ms = fake_mono;
	new_dir(dir, sizeof dir); log_start(dir);
	t_cmdq_precedence(); t_cmdq_expiry(); t_cmdq_overflow(); t_cmdq_safety();
	logstore_close();
	t_ramp(); t_dropout(); t_watchdog(); t_late(); t_sighup(); t_age_clock(); t_api();
	if (run_storage_tests) { int rc = run_storage_tests(); CHECK("part 1 run_storage_tests()", rc == 0); }
	else printf("NOTE Part 1 run_storage_tests() not present (stubs in use), skipped\n");
	printf("\n%d passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}

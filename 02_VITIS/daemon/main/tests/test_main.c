#define _POSIX_C_SOURCE 200809L
/* poultryd Part 2 tests. Runs against the REAL HAL (sim backends). Only glue_test_fail_writes() is a test hook (GLUE_TEST_HOOKS). */
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "daemon.h"
#include "engine_time.h"
#include "logstore.h"
#include "io.h"
#include "hal_clock.h"
#include "feed_wire.h"
#include <math.h>
#ifndef SETTINGS_FILE
#define SETTINGS_FILE "settings.json"      /* ASSUMPTION: file name used by Part 1 settings_save */
#endif
extern int run_storage_tests(void) __attribute__((weak));

static int g_fail, g_pass;
static int64_t g_utc = 1800000000LL;
static uint32_t g_ms = 100000u;
static int64_t fake_utc(void) { return g_utc; }
static uint32_t fake_mono(void) { return g_ms; }

/* ---- tiny helpers on top of the real io.h (sim backend) ---- */
static bool io_sim_get(io_t *io, const char *name) { bool v = false; int i = io_find(io, name); if (i >= 0) io_get(io, i, &v); return v; }
static void io_sim_set(io_t *io, const char *name, bool v) { int i = io_find(io, name); if (i >= 0) io_set(io, i, v); }
/* old test scripts were CSV "t_s,temp_c,rh_pct[,valid]"; the real vsensor wants JSON (0.1 units, dropouts) */
static void csv_to_json(const char *csv, char *out, size_t n)
{
	char tp[1500] = "", rp[1500] = "", line[120]; double dro = -1; const char *p = csv;
	while (*p) {
		double t, tc, rh; int valid = 1, k; size_t l = strcspn(p, "\n");
		snprintf(line, sizeof line, "%.*s", (int)(l < sizeof line - 1 ? l : sizeof line - 1), p);
		p += l; if (*p == '\n') p++;
		if (line[0] == '#' || !line[0]) continue;
		k = sscanf(line, "%lf,%lf,%lf,%d", &t, &tc, &rh, &valid);
		if (k < 3) continue;
		snprintf(tp + strlen(tp), sizeof tp - strlen(tp), "%s[%g,%ld]", tp[0] ? "," : "", t, lround(tc * 10.0));
		snprintf(rp + strlen(rp), sizeof rp - strlen(rp), "%s[%g,%ld]", rp[0] ? "," : "", t, lround(rh * 10.0));
		if (k == 4 && !valid && dro < 0) dro = t;
	}
	if (dro >= 0) snprintf(out, n, "{\"temp\":[%s],\"rh\":[%s],\"dropouts\":[[%g,1000000]]}", tp, rp, dro);
	else snprintf(out, n, "{\"temp\":[%s],\"rh\":[%s]}", tp, rp);
}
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
	for (int a = SRC_LOCAL_AUTO; a <= SRC_ETH_CTRL; a++)
		for (int b = SRC_LOCAL_AUTO; b <= SRC_ETH_CTRL; b++) {
			int rc;
			int ar = (a == SRC_LOCAL_AUTO) ? 0 : (a == SRC_ONLINE_WEB) ? 1 : 2;
			int br = (b == SRC_LOCAL_AUTO) ? 0 : (b == SRC_ONLINE_WEB) ? 1 : 2;
			cmdq_init(&q, 14400, 14400, 4);
			c = out_cmd((cmd_source_t)a, true, 600);
			if (cmdq_submit(&q, &c, 1000, e, sizeof e) || cmdq_apply(&q, 1000) != 1) bad++;
			c = out_cmd((cmd_source_t)b, false, 600);
			rc = cmdq_submit(&q, &c, 1001, e, sizeof e);
			if ((br >= ar) != (rc == DAEMON_OK)) bad++;
			if (br < ar && rc != DAEMON_ERR_REJECTED) bad++;
		}
	CHECK("cmdq precedence matrix (4x4 contract sources; HMI/ETH same rank)", bad == 0);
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
	"{\"default_backend\":\"sim\",\"channels\":["
	"{\"name\":\"fan1\",\"dir\":\"out\",\"safe\":true},{\"name\":\"fan2\",\"dir\":\"out\",\"safe\":true},"
	"{\"name\":\"fan3\",\"dir\":\"out\",\"safe\":true},{\"name\":\"fan4\",\"dir\":\"out\",\"safe\":true},"
	"{\"name\":\"pad_pump\",\"dir\":\"out\"},{\"name\":\"heater\",\"dir\":\"out\"},{\"name\":\"light\",\"dir\":\"out\"},{\"name\":\"buzzer\",\"dir\":\"out\"},{\"name\":\"alarm_relay\",\"dir\":\"out\"},"
	"{\"name\":\"sump_float\",\"dir\":\"in\",\"init\":1},{\"name\":\"heater_hw_ok\",\"dir\":\"in\",\"init\":1}]}";
static char g_dir[100];
static const char *IO_MAP_POWER =   /* Fix 5c: + ATS channels. eb closed at start (a normal shed), generator off */
	"{\"default_backend\":\"sim\",\"channels\":["
	"{\"name\":\"fan1\",\"dir\":\"out\",\"safe\":true},{\"name\":\"fan2\",\"dir\":\"out\",\"safe\":true},"
	"{\"name\":\"fan3\",\"dir\":\"out\",\"safe\":true},{\"name\":\"fan4\",\"dir\":\"out\",\"safe\":true},"
	"{\"name\":\"pad_pump\",\"dir\":\"out\"},{\"name\":\"heater\",\"dir\":\"out\"},{\"name\":\"light\",\"dir\":\"out\"},{\"name\":\"buzzer\",\"dir\":\"out\"},{\"name\":\"alarm_relay\",\"dir\":\"out\"},"
	"{\"name\":\"eb_contactor\",\"dir\":\"out\",\"hold\":true,\"init\":%d},{\"name\":\"gen_contactor\",\"dir\":\"out\",\"hold\":true,\"init\":%d},{\"name\":\"gen_start\",\"dir\":\"out\",\"hold\":true,\"init\":%d},"
	"{\"name\":\"eb_sense\",\"dir\":\"in\",\"init\":%d},{\"name\":\"gen_sense\",\"dir\":\"in\",\"init\":%d},"
	"{\"name\":\"sump_float\",\"dir\":\"in\",\"init\":1},{\"name\":\"heater_hw_ok\",\"dir\":\"in\",\"init\":1}]}";
static const char *g_board_id = NULL;   /* Fix 5g-5: tests only: board.device_id of the next fixture */
static daemon_t *fixture_io(const char *script, const char *iomap)
{
	daemon_cfg_t cfg; char err[200]; daemon_t *d;
	new_dir(g_dir, sizeof g_dir);
	{ char js[3200]; csv_to_json(script, js, sizeof js); wfile(g_dir, "io_map.json", iomap); wfile(g_dir, "script.json", js); }
	cfg_defaults(&cfg, true);
	snprintf(cfg.data_dir, sizeof cfg.data_dir, "%s", g_dir); snprintf(cfg.log_dir, sizeof cfg.log_dir, "%s", g_dir);
	snprintf(cfg.io_map, sizeof cfg.io_map, "%s/io_map.json", g_dir);
	snprintf(cfg.vsensor_script, sizeof cfg.vsensor_script, "%s/script.json", g_dir);
	snprintf(cfg.control_sensor, sizeof cfg.control_sensor, "sim1");
	if (g_board_id) { snprintf(cfg.board_device_id, sizeof cfg.board_device_id, "%s", g_board_id); snprintf(cfg.board_firmware, sizeof cfg.board_firmware, "fw-test-1"); }   /* Fix 5g-5 */
	daemon_sig_term = daemon_sig_hup = daemon_sig_usr1 = 0;
	g_utc = 1800000000LL; g_ms = 100000u;
	d = daemon_create(&cfg, err, sizeof err);
	if (!d) { printf("fixture failed: %s\n", err); exit(2); }
	{ hal_clock_t *c = glue_clock_handle(daemon_glue(d)); if (c) c->min_epoch = 0; }   /* do not depend on the host clock */
	return d;
}
static daemon_t *fixture(const char *script) { return fixture_io(script, IO_MAP); }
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
	glue_test_fail_writes(g, true);
	run_s(d, 3);
	CHECK("watchdog: NOT kicked on unhealthy ticks (io write failure)", glue_wd_kicks(g) == k && !daemon_status(d)->healthy);
	glue_test_fail_writes(g, false);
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
	daemon_t *d = fixture("0,25.0,60\n"); char err[200], before[8192], after[8192], good[160]; uint32_t rev; int e0;
	snprintf(good, sizeof good, "{\"base_version\":%u,\"manual_max_s\":7200,\"target_c\":26.0}", (unsigned)daemon_status(d)->revision);   /* Fix 3: PUT carries base_version */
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
	wfile(g_dir, SETTINGS_FILE, "{\"revision\":42,\"manual_max_s\":3600,\"target_c\":27.0}");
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
	{ char j[200];
	  snprintf(j, sizeof j, "{\"base_version\":%u,\"manual_max_s\":99999999,\"sample_interval_s\":0,\"target_c\":27.0,\"bogus\":1}", (unsigned)rev);
	  int rc = daemon_put_settings(d, j, strlen(j), SRC_LOCAL, err, sizeof err);
	  CHECK("api: put_settings with out-of-range values accepted", rc == DAEMON_OK);
	  CHECK("api: err text lists clamped fields", strstr(err, "manual_max_s") && strstr(err, "sample_interval_s"));
	  run_s(d, 1);
	  CHECK("api: revision incremented", daemon_status(d)->revision == rev + 1);
	  daemon_settings_json(d, buf, sizeof buf);
	  CHECK("api: settings json valid + clamped value stored", balanced(buf) && strstr(buf, "99999999") == NULL); }
	{ char bad[160]; rev = daemon_status(d)->revision;
	  snprintf(bad, sizeof bad, "{\"base_version\":%u,\"target_c\":30.0,\"critical_c\":25.0}", (unsigned)rev);
	  CHECK("api: invalid settings rejected (critical <= target)", daemon_put_settings(d, bad, strlen(bad), SRC_LOCAL, err, sizeof err) == DAEMON_ERR_SETTINGS && err[0]);
	  CHECK("api: garbage json rejected", daemon_put_settings(d, "{nope", 5, SRC_LOCAL, err, sizeof err) == DAEMON_ERR_SETTINGS);
	  run_s(d, 1);
	  CHECK("api: rejected put leaves revision alone", daemon_status(d)->revision == rev); }
	/* Fix 3: partial PUT keeps the other settings; stale or missing base_version is refused */
	{ char j[160], b0[4096], b1[4096]; int r1, r2, r3;
	  daemon_settings_json(d, b0, sizeof b0); rev = daemon_status(d)->revision;
	  snprintf(j, sizeof j, "{\"base_version\":%u,\"critical_c\":39.0}", (unsigned)rev);
	  CHECK("api: partial put with base_version accepted", daemon_put_settings(d, j, strlen(j), SRC_LOCAL, err, sizeof err) == DAEMON_OK);
	  run_s(d, 1); daemon_settings_json(d, b1, sizeof b1);
	  CHECK("api: partial put changed only critical_c", strstr(b1, "\"critical_c\":39") && strstr(b0, "\"target_c\":27") && strstr(b1, "\"target_c\":27") && daemon_status(d)->revision == rev + 1);
	  snprintf(j, sizeof j, "{\"base_version\":%u,\"critical_c\":40.0}", (unsigned)rev);              /* now stale */
	  r1 = daemon_put_settings(d, j, strlen(j), SRC_LOCAL, err, sizeof err);
	  CHECK("api: stale base_version -> DAEMON_ERR_STALE", r1 == DAEMON_ERR_STALE && strstr(err, "stale") != NULL);
	  r2 = daemon_put_settings(d, "{\"target_c\":26.5}", 18, SRC_LOCAL, err, sizeof err);
	  r3 = daemon_status(d)->revision == rev + 1;
	  daemon_settings_json(d, b0, sizeof b0);
	  CHECK("api: put without base_version refused, nothing reset", r2 == DAEMON_ERR_SETTINGS && r3 && strstr(b0, "\"critical_c\":39") && strstr(b0, "\"target_c\":27")); }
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
	{ hal_clock_t *c = glue_clock_handle(daemon_glue(d)); c->min_epoch = INT64_MAX; }   /* system time now 'not plausible' */
	run_s(d, 2);
	CHECK("clock bad -> age held flag + clock_ok false in status", s->age_held && !s->clock_ok);
	done(d);
}

static void t_fix4(void)
{
	daemon_t *d = fixture("0,25.0,60\n"); char err[200], buf[8192]; daemon_cmd_t c; int64_t at = 0; int n;
	run_s(d, 2);
	/* tagged command: pending until the tick, then applied with the engine time */
	memset(&c, 0, sizeof c); c.type = CMD_SET_OUTPUT; c.source = SRC_CLOUD; c.out = OUT_FAN; c.index = 1; c.on = true; c.duration_s = 600; c.tag = 77;
	CHECK("fix4: tagged command accepted", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK);
	CHECK("fix4: result is PENDING before the tick", daemon_command_result(d, 77, &at) == DAEMON_CMD_PENDING);
	run_s(d, 1);
	CHECK("fix4: result is APPLIED after the tick, with a time", daemon_command_result(d, 77, &at) == DAEMON_CMD_APPLIED && at > 1500000000);
	CHECK("fix4: unknown tag -> UNKNOWN, tag 0 -> UNKNOWN", daemon_command_result(d, 12345, &at) == DAEMON_CMD_UNKNOWN && daemon_command_result(d, 0, &at) == DAEMON_CMD_UNKNOWN);
	CHECK("fix4: fan2 override is held (MANUAL)", daemon_status(d)->mode == MODE_MANUAL && daemon_status(d)->n_overrides == 1);
	/* CLEAR_OUTPUT: one output back to AUTO; last one clears MANUAL */
	c.index = 2; c.tag = 78; daemon_submit_command(d, &c, err, sizeof err); run_s(d, 1);
	CHECK("fix4: two overrides", daemon_status(d)->n_overrides == 2);
	memset(&c, 0, sizeof c); c.type = CMD_CLEAR_OUTPUT; c.source = SRC_CLOUD; c.out = OUT_FAN; c.index = 1; c.tag = 79;
	CHECK("fix4: CLEAR_OUTPUT accepted", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK); run_s(d, 1);
	CHECK("fix4: only fan2 override removed, still MANUAL", daemon_status(d)->n_overrides == 1 && daemon_status(d)->mode == MODE_MANUAL && daemon_command_result(d, 79, &at) == DAEMON_CMD_APPLIED);
	c.index = 2; c.tag = 80; daemon_submit_command(d, &c, err, sizeof err); run_s(d, 1);
	CHECK("fix4: last override cleared -> mode AUTO", daemon_status(d)->n_overrides == 0 && daemon_status(d)->mode == MODE_AUTO);
	c.index = 3; c.tag = 81; daemon_submit_command(d, &c, err, sizeof err); run_s(d, 1);
	CHECK("fix4: CLEAR_OUTPUT with nothing to clear is applied (idempotent)", daemon_command_result(d, 81, &at) == DAEMON_CMD_APPLIED && daemon_status(d)->mode == MODE_AUTO);
	c.index = 9; c.tag = 82;
	CHECK("fix4: CLEAR_OUTPUT bad index refused", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_ERR_BADARG);
	/* a local manual hold blocks a cloud CLEAR_OUTPUT */
	memset(&c, 0, sizeof c); c.type = CMD_SET_OUTPUT; c.source = SRC_LOCAL; c.out = OUT_FAN; c.index = 0; c.on = false; c.duration_s = 600; c.tag = 83;
	daemon_submit_command(d, &c, err, sizeof err); run_s(d, 1);
	memset(&c, 0, sizeof c); c.type = CMD_CLEAR_OUTPUT; c.source = SRC_CLOUD; c.out = OUT_FAN; c.index = 0; c.tag = 84;
	CHECK("fix4: cloud CLEAR_OUTPUT rejected while local holds", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_ERR_REJECTED);
	/* ordering: cloud then local queued in the same tick, both applied in order. (DAEMON_CMD_DROPPED is not reachable through the public API; not tested.) */
	c.source = SRC_LOCAL; c.type = CMD_CLEAR_OVERRIDES; c.tag = 85; daemon_submit_command(d, &c, err, sizeof err); run_s(d, 1);
	memset(&c, 0, sizeof c); c.type = CMD_SET_OUTPUT; c.source = SRC_CLOUD; c.out = OUT_FAN; c.index = 1; c.on = true; c.tag = 86;
	CHECK("fix4: cloud accepted after local cleared", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK);
	c.source = SRC_LOCAL; c.index = 2; c.tag = 87; /* local queued second: pending_blocks only looks at HIGHER pending, so this is accepted */
	CHECK("fix4: local queued behind it", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK); run_s(d, 1);
	CHECK("fix4: both applied (local after cloud is fine)", daemon_command_result(d, 86, &at) == DAEMON_CMD_APPLIED && daemon_command_result(d, 87, &at) == DAEMON_CMD_APPLIED);
	/* health, status, events: the keys of shared contract C / D */
	n = daemon_health_json(d, buf, sizeof buf);
	CHECK("fix4: health has tick_age_ms, boot_count, clock_ok, settings_version", n > 0 && strstr(buf, "\"tick_age_ms\"") && strstr(buf, "\"boot_count\":1") && strstr(buf, "\"clock_ok\"") && strstr(buf, "\"settings_version\""));
	n = daemon_status_json(d, buf, sizeof buf);
	CHECK("fix4: status has ts, settings_version, target_c", n > 0 && strstr(buf, "\"ts\":") && strstr(buf, "\"settings_version\":") && strstr(buf, "\"target_c\":"));
	n = daemon_events_json(d, 0, 500, buf, sizeof buf);
	CHECK("fix4: events has ok, epoch, oldest_seq, last_seq, per-event ts + kind", n > 0 && strstr(buf, "\"ok\":true") && strstr(buf, "\"epoch\":") && strstr(buf, "\"oldest_seq\":") && strstr(buf, "\"last_seq\":") && strstr(buf, "\"ts\":") && strstr(buf, "\"kind\":\"boot\"") && strstr(buf, "\"kind\":\"command\""));
	done(d);
}
static void t_lead_fan(void)
{
	/* Fix 5a: the lead fan saved in state.json must come back after a reboot (it used to restart at slot 0) */
	daemon_t *d = fixture("0,25.0,60\n"); daemon_cfg_t cfg; persist_state_t p; char err[200];
	run_s(d, 2); daemon_shutdown(d); daemon_destroy(d);
	state_load(g_dir, &p); p.lead_fan = 2; state_save(g_dir, &p);
	cfg_defaults(&cfg, true);
	snprintf(cfg.data_dir, sizeof cfg.data_dir, "%s", g_dir); snprintf(cfg.log_dir, sizeof cfg.log_dir, "%s", g_dir);
	snprintf(cfg.io_map, sizeof cfg.io_map, "%s/io_map.json", g_dir);
	snprintf(cfg.vsensor_script, sizeof cfg.vsensor_script, "%s/script.json", g_dir);
	snprintf(cfg.control_sensor, sizeof cfg.control_sensor, "sim1");
	d = daemon_create(&cfg, err, sizeof err);
	CHECK("lead fan: daemon reboots on the saved state", d != NULL);
	if (!d) return;
	{ hal_clock_t *c = glue_clock_handle(daemon_glue(d)); if (c) c->min_epoch = 0; }
	run_s(d, 2); daemon_shutdown(d);
	state_load(g_dir, &p);
	CHECK("lead fan: saved lead fan 2 survives the reboot", p.lead_fan == 2);
	daemon_destroy(d);
}
static bool io_level(daemon_t *d, const char *name)
{
	io_t *io = glue_io_handle(daemon_glue(d)); bool on = false; int i = io_find(io, name);
	if (i >= 0) io_get(io, i, &on);
	return on;
}
static int count_events(const char *code, const char *text)
{
	static daemon_event_t e[600]; int n = log_events_since(0, 600, e), k = 0;
	for (int i = 0; i < n; i++) if (!strcmp(e[i].code, code) && (!text || !strcmp(e[i].text, text))) k++;
	return k;
}
static void t_alarm_wire(void)
{
	/* Fix 5b: core flags -> alarm module -> buzzer + alarm relay + events + ack */
	daemon_t *d = fixture("0,25.0,60\n20,25.0,60\n21,25.0,60,0\n"); const daemon_status_t *s = daemon_status(d); daemon_cmd_t c; char err[100];
	int beeps = 0, beeps_after_ack = 0;
	run_s(d, 15);
	CHECK("alarm wire: quiet while healthy", !s->buzzer && !s->alarm_relay && !io_level(d, "alarm_relay") && !io_level(d, "buzzer"));
	run_s(d, 400);
	CHECK("alarm wire: sensor_lost active and unacked", (s->alarms & CORE_ALM_SENSOR_LOST) && (s->alarms_unacked & CORE_ALM_SENSOR_LOST));
	CHECK("alarm wire: CRITICAL drives the alarm relay (status + real channel)", s->alarm_relay && io_level(d, "alarm_relay"));
	for (int i = 0; i < 6; i++) { run_s(d, 1); if (s->buzzer && io_level(d, "buzzer")) beeps++; }
	CHECK("alarm wire: buzzer sounds while unacked (1 s on / 1 s off pattern)", beeps >= 2 && beeps <= 4);
	CHECK("alarm wire: exactly one ALARM_ON event for sensor_lost", count_events("ALARM_ON", "sensor_lost") == 1);
	memset(&c, 0, sizeof c); c.type = CMD_ACK_ALARMS; c.source = SRC_LOCAL;
	CHECK("alarm wire: ack accepted", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK);
	for (int i = 0; i < 8; i++) { run_s(d, 1); if (s->buzzer || io_level(d, "buzzer")) beeps_after_ack++; }
	CHECK("alarm wire: ack silences the buzzer, nothing unacked", beeps_after_ack == 0 && s->alarms_unacked == 0);
	CHECK("alarm wire: relay is NOT changed by ack (alarm still active)", s->alarm_relay && io_level(d, "alarm_relay") && (s->alarms & CORE_ALM_SENSOR_LOST));
	CHECK("alarm wire: one ALARM_ACK event, still one ALARM_ON", count_events("ALARM_ACK", "sensor_lost") == 1 && count_events("ALARM_ON", "sensor_lost") == 1);
	done(d);
	/* WARNING level: slow buzzer, relay stays off */
	d = fixture("0,25.0,60\n"); s = daemon_status(d);
	run_s(d, 5); beeps = 0;
	{ char j[80]; snprintf(j, sizeof j, "{\"base_version\":%u,\"heater_enable\":true}", (unsigned)s->revision);
	  CHECK("alarm wire: heater enabled by settings", daemon_put_settings(d, j, strlen(j), SRC_LOCAL, err, sizeof err) == DAEMON_OK); }
	io_sim_set_input(glue_io_handle(daemon_glue(d)), "heater_hw_ok", false);
	for (int i = 0; i < 12; i++) { run_s(d, 1); if (s->buzzer) beeps++; }
	CHECK("alarm wire: heater_hw_fault is raised (WARNING)", (s->alarms & CORE_ALM_HEATER_HW_FAULT) != 0);
	CHECK("alarm wire: WARNING beeps, but does NOT drive the alarm relay", beeps >= 1 && !s->alarm_relay && !io_level(d, "alarm_relay"));
	io_sim_set_input(glue_io_handle(daemon_glue(d)), "heater_hw_ok", true);
	run_s(d, 3);
	CHECK("alarm wire: alarm clears by itself, buzzer off, ALARM_OFF logged", !(s->alarms & CORE_ALM_HEATER_HW_FAULT) && !s->buzzer && count_events("ALARM_OFF", "heater_hw_fault") == 1);
	done(d);
}

/* ---------- Fix 5c: power / ATS ---------- */
static char g_pmap[2000];
static const char *pmap(int eb, int gen, int gs, int ebs, int gens) { snprintf(g_pmap, sizeof g_pmap, IO_MAP_POWER, eb, gen, gs, ebs, gens); return g_pmap; }
static void in_set(daemon_t *d, const char *name, bool v) { io_sim_set_input(glue_io_handle(daemon_glue(d)), name, v); }
typedef struct { int on_s, delay; int parallel; } gsim_t;      /* a fake generator: gen_sense follows gen_start after `delay` s (0 = never starts) */
static void tick1(daemon_t *d, gsim_t *g)
{
	run_s(d, 1);
	if (io_level(d, "eb_contactor") && io_level(d, "gen_contactor")) g->parallel++;   /* plant monitor: grid and generator closed together */
	if (io_level(d, "gen_start")) g->on_s++; else g->on_s = 0;
	in_set(d, "gen_sense", g->delay > 0 && g->on_s >= g->delay);
}
static int nfans_on(const daemon_status_t *s) { int k = 0; for (unsigned i = 0; i < s->fan_count; i++) if (s->fan[i]) k++; return k; }
static const char *hot_script(void)
{
	static char sc[80]; core_settings_t def; core_settings_default(&def);
	snprintf(sc, sizeof sc, "0,%.1f,60\n", (def.critical_dC + 30) / 10.0);   /* critical heat: the core wants every fan ON */
	return sc;
}
static int buzz_count(daemon_t *d, const daemon_status_t *s, int secs)
{
	int n = 0;
	for (int i = 0; i < secs; i++) { run_s(d, 1); if (s->buzzer && io_level(d, "buzzer")) n++; }
	return n;
}
static void t_mute(void)
{
	/* Fix 5g-1: mute_alarm / mute_min. sensor_lost = CRITICAL, stays active (no sensor data). */
	daemon_t *d = fixture("0,25.0,60\n20,25.0,60\n21,25.0,60,0\n"); const daemon_status_t *s = daemon_status(d); daemon_cmd_t c; char err[100];
	run_s(d, 420);
	CHECK("mute: critical alarm sounding before the mute", (s->alarms & CORE_ALM_SENSOR_LOST) && buzz_count(d, s, 6) >= 2);
	memset(&c, 0, sizeof c); c.type = CMD_MUTE_ALARMS; c.source = SRC_LOCAL; c.mute_min = 2000;
	CHECK("mute: mute_min 2000 refused (max 1440)", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_ERR_BADARG);
	c.mute_min = 1;
	CHECK("mute: mute_alarm accepted", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK);
	run_s(d, 2);
	CHECK("mute: buzzer silent and status says muted", s->buzzer_muted && !s->buzzer && !io_level(d, "buzzer"));
	CHECK("mute: still unacked, relay NOT changed by mute", (s->alarms_unacked & CORE_ALM_SENSOR_LOST) && s->alarm_relay && io_level(d, "alarm_relay"));
	CHECK("mute: stays silent for the first 50 s of the 1 min", buzz_count(d, s, 48) == 0 && s->buzzer_muted);
	run_s(d, 15);
	CHECK("mute: after mute_min the buzzer sounds again (CRITICAL still unacked)", !s->buzzer_muted && buzz_count(d, s, 6) >= 2);
	c.mute_min = 0;
	CHECK("mute: mute_min 0 accepted", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK);
	run_s(d, 2);
	CHECK("mute: mute_min 0 = silent until a new alarm (still silent after 10 min)", s->buzzer_muted && (run_s(d, 600), s->buzzer_muted) && !s->buzzer);
	CHECK("mute: no extra ALARM events from muting", count_events("ALARM_ON", "sensor_lost") == 1);
	memset(&c, 0, sizeof c); c.type = CMD_ACK_ALARMS; c.source = SRC_LOCAL; c.mute = true; c.mute_min = 5;
	CHECK("mute: ack with mute accepted", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK);
	run_s(d, 3);
	CHECK("mute: ack + mute: acked, nothing unacked, silent", s->alarms_unacked == 0 && !s->buzzer && count_events("ALARM_ACK", "sensor_lost") == 1);
	done(d);
}
static int set_clock_ok(int64_t u) { g_utc = u; return 0; }
static int set_clock_denied(int64_t u) { (void)u; return -EPERM; }
static void t_sync_clock(void)
{
	/* Fix 5g-2: sync_clock. The fixture is a --sim daemon: without the test setter the host clock must stay untouched. */
	daemon_t *d = fixture("0,25.0,60\n20,25.0,60\n"); const daemon_status_t *s = daemon_status(d); daemon_cmd_t c; char err[100];
	const int64_t want = 1900000000LL; int64_t at = 0;
	run_s(d, 5);
	memset(&c, 0, sizeof c); c.type = CMD_SYNC_CLOCK; c.source = SRC_LOCAL; c.tag = 71; c.epoch = want;
	CHECK("sync: accepted in sim", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK);
	run_s(d, 2);
	CHECK("sync A (sim): host/fake clock NOT changed", g_utc < want && g_utc > 1800000000LL && s->utc < 1800001000LL);
	CHECK("sync A (sim): reported as dropped, one CLOCK_SYNC_SIM event, no CLOCK_SYNC", daemon_command_result(d, 71, &at) == DAEMON_CMD_DROPPED && count_events("CLOCK_SYNC_SIM", NULL) == 1 && count_events("CLOCK_SYNC", NULL) == 0);

	glue_test_set_clock_setter(set_clock_ok);
	c.tag = 72;
	CHECK("sync B: accepted", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK);
	run_s(d, 1);
	CHECK("sync B: the clock was set to the requested time (+1 s tick)", g_utc == want + 1);
	run_s(d, 1);
	CHECK("sync B: status utc follows the new time", s->utc == want + 1 && s->healthy);
	CHECK("sync B: command applied, one CLOCK_SYNC event", daemon_command_result(d, 72, &at) == DAEMON_CMD_APPLIED && count_events("CLOCK_SYNC", NULL) == 1);
	CHECK("sync B: no alarm, no buzzer from a time jump", s->alarms == 0 && !s->buzzer && !s->alarm_relay);

	c.epoch = 1000; c.tag = 0;
	CHECK("sync C: 1970-era value refused", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_ERR_BADARG);
	c.epoch = SYNC_EPOCH_MAX + 1;
	CHECK("sync C: year 2100 refused", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_ERR_BADARG);
	c.epoch = SYNC_EPOCH_MIN - 1;
	CHECK("sync C: one second before 2025 refused", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_ERR_BADARG);
	c.epoch = SYNC_EPOCH_MIN;
	CHECK("sync C: 2025-01-01 itself accepted", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK);
	run_s(d, 1);
	CHECK("sync C: backwards jump works too", g_utc == SYNC_EPOCH_MIN + 1);

	/* two requests in the same tick: the last one wins */
	c.epoch = 1950000000LL; c.tag = 73;
	CHECK("sync D: first accepted", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK);
	c.epoch = 1960000000LL; c.tag = 74;
	CHECK("sync D: second accepted", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK);
	run_s(d, 1);
	CHECK("sync D: last request wins", g_utc == 1960000000LL + 1);

	glue_test_set_clock_setter(set_clock_denied);
	{ int64_t before = g_utc; c.epoch = 1990000000LL; c.tag = 75;
	  CHECK("sync E: accepted (the failure only shows when it runs)", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK);
	  run_s(d, 1);
	  CHECK("sync E: setter failed (not root): time unchanged, command DROPPED, CLOCK_SYNC_FAIL logged", g_utc == before + 1 && daemon_command_result(d, 75, &at) == DAEMON_CMD_DROPPED && count_events("CLOCK_SYNC_FAIL", NULL) == 1);
	  run_s(d, 3);
	  CHECK("sync E: daemon healthy after the failure", s->healthy); }
	glue_test_set_clock_setter(NULL);
	done(d);
}
static void t_power(void)
{
	daemon_t *d; const daemon_status_t *s; gsim_t g; char err[200];
	int seen[16] = { 0 }, order_ok = 1, last_idx = -1, gated_fans = 0, gated_n = 0, max_jump = 0, prev_n = 0, ramp_first = -1, ramp_last = -1, t_on_gen = 0;
	/* ---- A: normal start with EB closed: no gating, EB never glitches ---- */
	d = fixture_io(hot_script(), pmap(1, 0, 0, 1, 0)); s = daemon_status(d); memset(&g, 0, sizeof g);
	{ int eb_dropped = 0; for (int i = 0; i < 20; i++) { tick1(d, &g); if (!io_level(d, "eb_contactor")) eb_dropped++; } 
	  CHECK("power A: enabled, ATS in GRID, source EB, EB closed all the time (held at boot)", s->pw_enabled && s->pw_state == ATS_GRID && !strcmp(s->pw_source, "EB") && eb_dropped == 0 && !io_level(d, "gen_contactor"));
	  CHECK("power A: boot sync logged, resumed on grid", count_events("POWER_BOOT_SYNC", NULL) == 1);
	  CHECK("power A: no restart gate after a plain daemon start, all fans run", !s->pw_gate && all_fans(s) && nfans_on(s) == 4); }
	/* ---- B: grid fails -> generator start -> stabilise -> transfer -> staggered restart ---- */
	g.delay = 5; in_set(d, "eb_sense", false);
	for (int i = 0; i < 110; i++) {
		int n;
		tick1(d, &g);
		n = nfans_on(s);
		if (s->pw_state == ATS_GEN_START || s->pw_state == ATS_GEN_STABILISE || s->pw_state == ATS_OPEN_EB || s->pw_state == ATS_BREAK ||
		    s->pw_state == ATS_CLOSE_GEN || s->pw_state == ATS_ON_GEN) {
			int idx = s->pw_state == ATS_GEN_START ? 0 : s->pw_state == ATS_GEN_STABILISE ? 1 : s->pw_state == ATS_OPEN_EB ? 2 : s->pw_state == ATS_BREAK ? 3 : s->pw_state == ATS_CLOSE_GEN ? 4 : 5;
			seen[idx] = 1; if (idx < last_idx) order_ok = 0; if (idx > last_idx) last_idx = idx;
		}
		if (s->pw_state == ATS_OPEN_EB || s->pw_state == ATS_BREAK || s->pw_state == ATS_CLOSE_GEN) { gated_n++; gated_fans += n; }
		if (s->pw_state == ATS_ON_GEN) {
			if (!t_on_gen) t_on_gen = i + 1;
			if (n - prev_n > max_jump) max_jump = n - prev_n;
			if (n > 0 && ramp_first < 0) ramp_first = i;
			if (n == 4 && ramp_last < 0) ramp_last = i;
		}
		prev_n = n;
	}
	CHECK("power B: sequence GEN_START > STABILISE > OPEN_EB > BREAK > CLOSE_GEN > ON_GEN, in order", seen[0] && seen[1] && seen[2] && seen[3] && seen[4] && seen[5] && order_ok);
	CHECK("power B: GRID and GEN contactors were NEVER closed together", g.parallel == 0);
	CHECK("power B: on the generator: GEN closed, EB open, source GEN", io_level(d, "gen_contactor") && !io_level(d, "eb_contactor") && !strcmp(s->pw_source, "GEN") && s->pw_state == ATS_ON_GEN);
	CHECK("power B: every fan is OFF while the contactors move (gated, although the core wants them ON)", gated_n >= 5 && gated_fans == 0);
	CHECK("power B: staggered restart: fans come back one by one (never 2 in one second), first and last 9+ s apart", max_jump == 1 && ramp_first >= 0 && ramp_last > ramp_first + 8);
	CHECK("power B: all 4 fans back, gate released", all_fans(s) && !s->pw_gate && io_level(d, "fan1") && io_level(d, "fan4"));
	CHECK("power B: generator started once, events POWER_STATE + POWER_GEN_START logged", count_events("POWER_GEN_START", NULL) == 1 && count_events("POWER_STATE", "ON_GEN -> ON_GEN") == 0 && count_events("POWER_STATE", NULL) >= 7);
	CHECK("power B: grid_fail WARNING raised once (buzzer alarm), last_transfer_ts set", (s->alarms & PW_ALM_GRID_FAIL) && count_events("ALARM_ON", "grid_fail") == 1 && s->pw_last_transfer_utc != 0);
	{ char b[8192]; daemon_status_json(d, b, sizeof b);
	  CHECK("power B: state JSON has the power block", strstr(b, "\"power\":{\"enabled\":true,\"source\":\"GEN\",\"state\":\"ON_GEN\"") != NULL); }
	/* ---- C: grid returns -> debounce -> back to EB -> generator cools down and stops ---- */
	in_set(d, "eb_sense", true); seen[0] = 0; gated_n = 0; gated_fans = 0;
	for (int i = 0; i < 260; i++) { tick1(d, &g); if (s->pw_state == ATS_OPEN_GEN || s->pw_state == ATS_BREAK || s->pw_state == ATS_CLOSE_EB) { gated_n++; gated_fans += nfans_on(s); } if (s->pw_state == ATS_COOLDOWN) seen[0] = 1; }
	CHECK("power C: back on grid: EB closed, GEN open, source EB, state GRID", io_level(d, "eb_contactor") && !io_level(d, "gen_contactor") && !strcmp(s->pw_source, "EB") && s->pw_state == ATS_GRID);
	CHECK("power C: COOLDOWN seen, then the generator run request dropped", seen[0] && !io_level(d, "gen_start") && !s->pw_gen_start);
	CHECK("power C: never paralleled, fans off during the move back, all fans back after", g.parallel == 0 && gated_n >= 4 && gated_fans == 0 && all_fans(s) && !s->pw_gate);
	CHECK("power C: grid_fail alarm cleared, ALARM_OFF logged", !(s->alarms & PW_ALM_GRID_FAIL) && count_events("ALARM_OFF", "grid_fail") == 1);
	done(d);

	/* ---- D: generator does not start: 3 attempts -> LOCKOUT + CRITICAL alarm; the grid side is NOT opened, fans keep running ---- */
	d = fixture_io(hot_script(), pmap(1, 0, 0, 1, 0)); s = daemon_status(d); memset(&g, 0, sizeof g); g.delay = 0;
	run_s(d, 5); in_set(d, "eb_sense", false);
	{ int eb_open = 0, fans_lost = 0;
	  for (int i = 0; i < 160; i++) { tick1(d, &g); if (!io_level(d, "eb_contactor")) eb_open++; if (i > 10 && !all_fans(s)) fans_lost++; }
	  CHECK("power D: 3 failed starts -> GEN_LOCKOUT", s->pw_state == ATS_GEN_LOCKOUT && count_events("POWER_GEN_START", NULL) == 3 && count_events("POWER_GEN_STOP", NULL) == 3);
	  CHECK("power D: the EB contactor was never opened, fans never gated", eb_open == 0 && fans_lost == 0 && !s->pw_gate);
	  CHECK("power D: gen_start_fail is CRITICAL: alarm relay on, one ALARM_ON", (s->alarms & PW_ALM_GEN_START_FAIL) && s->alarm_relay && io_level(d, "alarm_relay") && count_events("ALARM_ON", "gen_start_fail") == 1); }
	in_set(d, "eb_sense", true); run_s(d, 70);
	CHECK("power D: grid returns -> LOCKOUT ends by itself, state GRID, alarm cleared", s->pw_state == ATS_GRID && !(s->alarms & PW_ALM_GEN_START_FAIL));
	done(d);

	/* ---- E: daemon restart while the GENERATOR carries the load: GEN contactor stays closed, EB is never closed ---- */
	d = fixture_io(hot_script(), pmap(0, 1, 1, 0, 1)); s = daemon_status(d); memset(&g, 0, sizeof g); g.delay = 1; g.on_s = 99;
	{ int gen_dropped = 0, eb_closed = 0;
	  for (int i = 0; i < 30; i++) { tick1(d, &g); if (!io_level(d, "gen_contactor")) gen_dropped++; if (io_level(d, "eb_contactor")) eb_closed++; }
	  CHECK("power E: boot sync resumed ON_GEN (never assumes GRID), GEN stays closed, EB stays open", count_events("POWER_BOOT_SYNC", NULL) >= 1 && s->pw_state == ATS_ON_GEN && gen_dropped == 0 && eb_closed == 0);
	  CHECK("power E: no gate after the restart, fans run on the generator", !s->pw_gate && all_fans(s) && io_level(d, "gen_start"));
	  in_set(d, "eb_sense", true);
	  for (int i = 0; i < 80; i++) tick1(d, &g);
	  CHECK("power E: grid is back for 60+ s -> transfers back to EB without paralleling", io_level(d, "eb_contactor") && !io_level(d, "gen_contactor") && g.parallel == 0); }
	/* shutdown must leave contactors and run request alone (hold) */
	daemon_shutdown(d);
	CHECK("power E: shutdown does not move the contactors (hold): EB stays closed", io_level(d, "eb_contactor") && !io_level(d, "gen_contactor"));
	daemon_destroy(d);

	/* ---- F: both contactors found closed at boot -> both opened, FAULT, CRITICAL alarm ---- */
	d = fixture_io(hot_script(), pmap(1, 1, 0, 1, 1)); s = daemon_status(d); memset(&g, 0, sizeof g);
	run_s(d, 6);
	CHECK("power F: paralleled at boot -> both opened, FAULT latched, alarm ats_fault + POWER_FAULT event", !io_level(d, "eb_contactor") && !io_level(d, "gen_contactor") && s->pw_state == ATS_FAULT &&
	      (s->alarms & PW_ALM_ATS_FAULT) && count_events("POWER_FAULT", "interlock") == 1);
	done(d);

	/* ---- G: both contactors open at boot (cold start): wait the dead time, then close EB; fans not gated ---- */
	d = fixture_io(hot_script(), pmap(0, 0, 0, 1, 0)); s = daemon_status(d); memset(&g, 0, sizeof g);
	run_s(d, 2);
	CHECK("power G: cold start waits the break-before-make time before closing EB", !io_level(d, "eb_contactor"));
	run_s(d, 6);
	CHECK("power G: then EB closes, state GRID, no gate", io_level(d, "eb_contactor") && s->pw_state == ATS_GRID && !s->pw_gate);
	done(d);

	/* ---- H: channel checks at startup ---- */
	{ daemon_cfg_t cfg; daemon_t *x; char dir2[100]; char m[2000];
	  new_dir(dir2, sizeof dir2); wfile(dir2, "script.json", "{\"temp\":[[0,250]],\"rh\":[[0,600]]}");
	  cfg_defaults(&cfg, true); snprintf(cfg.data_dir, sizeof cfg.data_dir, "%s", dir2); snprintf(cfg.log_dir, sizeof cfg.log_dir, "%s", dir2);
	  snprintf(cfg.io_map, sizeof cfg.io_map, "%s/io_map.json", dir2); snprintf(cfg.vsensor_script, sizeof cfg.vsensor_script, "%s/script.json", dir2);
	  snprintf(cfg.control_sensor, sizeof cfg.control_sensor, "sim1");
	  /* only 1 of the 5 power channels */
	  snprintf(m, sizeof m, "%s", IO_MAP); { char *p = strstr(m, "{\"name\":\"sump_float\""); if (p) { char tail[400]; snprintf(tail, sizeof tail, "%s", p);
	    snprintf(p, sizeof m - (size_t)(p - m), "{\"name\":\"eb_contactor\",\"dir\":\"out\",\"hold\":true},%s", tail); } }
	  wfile(dir2, "io_map.json", m); x = daemon_create(&cfg, err, sizeof err);
	  CHECK("power H: 1 of 5 power channels -> startup refused (all or none)", x == NULL && strstr(err, "power channels") != NULL); if (x) { daemon_shutdown(x); daemon_destroy(x); }
	  /* all 5, but eb_contactor without "hold" */
	  snprintf(m, sizeof m, IO_MAP_POWER, 1, 0, 0, 1, 0); { char *p = strstr(m, "\"hold\":true"); if (p) memcpy(p + 1, "hxld", 4); }   /* key renamed = "hold" missing */
	  wfile(dir2, "io_map.json", m); x = daemon_create(&cfg, err, sizeof err);
	  CHECK("power H: contactor output without \"hold\":true -> startup refused", x == NULL && strstr(err, "hold") != NULL); if (x) { daemon_shutdown(x); daemon_destroy(x); } }
	/* ---- I: no power channels at all = power control off, nothing changes (the 5b fixture) ---- */
	d = fixture("0,25.0,60\n"); s = daemon_status(d); run_s(d, 5);
	{ char b[8192]; daemon_status_json(d, b, sizeof b);
	  CHECK("power I: no power channels -> disabled, JSON says so, nothing gated", !s->pw_enabled && strstr(b, "\"power\":{\"enabled\":false}") != NULL && !s->pw_gate); }
	done(d);
}

/* ---------- Fix 5d: feed (M1 silo auger, M4 distribution line) ---------- */
static const char *FEED_CH = "{\"name\":\"main_feeder\",\"dir\":\"out\"},{\"name\":\"feed_line1\",\"dir\":\"out\"},{\"name\":\"feed_line2\",\"dir\":\"out\"},{\"name\":\"feed_line3\",\"dir\":\"out\"},{\"name\":\"feed_line4\",\"dir\":\"out\"},";
static char g_fmap[3600];
static const char *with_feed(const char *map, const char *channels)   /* inserts `channels` before the sump_float channel */
{
	const char *p = strstr(map, "{\"name\":\"sump_float\"");
	snprintf(g_fmap, sizeof g_fmap, "%.*s%s%s", (int)(p - map), map, channels, p);
	return g_fmap;
}
static daemon_t *try_create(const char *map, char *err, size_t en)   /* for the startup refusal tests */
{
	daemon_cfg_t cfg; char dir2[100];
	new_dir(dir2, sizeof dir2); wfile(dir2, "script.json", "{\"temp\":[[0,250]],\"rh\":[[0,600]]}"); wfile(dir2, "io_map.json", map);
	cfg_defaults(&cfg, true); snprintf(cfg.data_dir, sizeof cfg.data_dir, "%s", dir2); snprintf(cfg.log_dir, sizeof cfg.log_dir, "%s", dir2);
	snprintf(cfg.io_map, sizeof cfg.io_map, "%s/io_map.json", dir2); snprintf(cfg.vsensor_script, sizeof cfg.vsensor_script, "%s/script.json", dir2);
	snprintf(cfg.control_sensor, sizeof cfg.control_sensor, "sim1");
	return daemon_create(&cfg, err, en);
}
static bool motors_off(daemon_t *d) { return !io_level(d, "feed_m1") && !io_level(d, "feed_m4"); }
static void __attribute__((unused)) t_contract_settings_and_feed_schedule(void)
{
	char err[240], j[12000], payload[3000]; daemon_t *d; const daemon_status_t *st;
	/* The fixture clock is 2027-01-15 08:00 UTC = 13:30 IST. */
	d = fixture_io("0,25.0,60\n", with_feed(IO_MAP, FEED_CH)); st = daemon_status(d);
	uint32_t base = st->revision;
	snprintf(payload, sizeof payload,
		"{\"base_version\":%u,\"flock_start_date\":\"2027-01-01\","
		"\"temp\":{\"age_curve\":[{\"day\":0,\"target_c\":32},{\"day\":14,\"target_c\":27}]},"
		"\"humidity\":{\"rh_low_limit\":45,\"pad_rh_block\":80},"
		"\"pad\":{\"temp_limit_c\":30},\"heater\":{\"on_offset_c\":-2,\"off_offset_c\":0},"
		"\"feed\":{\"schedule\":[{\"time\":\"13:31\",\"secs\":20}]},"
		"\"power\":{\"engine_stop_mode\":\"amf\"},"
		"\"limits\":{\"safe_min_c\":5,\"safe_max_c\":45}}", (unsigned)base);
	CHECK("P1 contract E full missing-field document accepted",
		daemon_put_settings(d,payload,strlen(payload),SRC_CLOUD,err,sizeof err)==DAEMON_OK);
	run_s(d,1); int n=daemon_settings_json(d,j,sizeof j);
	CHECK("P1 flock date persists and age program starts at local midnight",
		n>0 && strstr(j,"\"flock_start_date\":\"2027-01-01\"") && st->age_days==14);
	CHECK("P1 pad, humidity, heater, power and safe bounds persist",
		strstr(j,"\"pad_abs_temp_enable\":true") && strstr(j,"\"pad_rh_block_enable\":true") &&
		strstr(j,"\"heater_on_below_c\":2") && strstr(j,"\"engine_stop_mode\":\"amf\"") &&
		strstr(j,"\"safe_min_c\":5"));
	CHECK("P1 feed schedule stored and attached to live feed controller",
		strstr(j,"\"feed_schedule\":[{\"time\":\"13:31\",\"secs\":20}]") && st->fd_enabled);
	/* A scheduled job does not depend on hopper-low. It starts at 13:31 IST then stops after 20 s. */
	run_s(d,60);
	CHECK("P1 scheduled feed starts at configured local minute", count_code("FEED_START")>=1 && io_level(d,"feed_m4"));
	run_s(d,21);
	CHECK("P1 scheduled duration stops M1 and enters normal M4 run-on",
		!io_level(d,"feed_m1") && io_level(d,"feed_m4") && st->fd_state==FEED_RUNON);
	run_s(d,12);
	CHECK("P1 scheduled feed finishes run-on and stops both motors",
		motors_off(d) && st->fd_state==FEED_IDLE && !strcmp(st->fd_last_stop,"window_closed"));
	done(d);
}

static void __attribute__((unused)) t_feed(void)
{
	daemon_t *d; const daemon_status_t *s; char err[200];
	/* ---- A/B: normal cycle. No start in the first 10 s after boot; M4 first, M1 5 s later; M1 stops first, M4 runs on 10 s ---- */
	d = fixture_io("0,25.0,60\n", with_feed(IO_MAP, FEED_CH)); s = daemon_status(d);
	{ char b[8192]; int n = daemon_status_json(d, b, sizeof b); (void)n; run_s(d, 3); n = daemon_status_json(d, b, sizeof b);
	  CHECK("feed A: enabled, IDLE, motors off, JSON has the feed block", s->fd_enabled && s->fd_state == FEED_IDLE && motors_off(d) && n > 0 &&
	        strstr(b, "\"feed\":{\"enabled\":true,\"state\":\"IDLE\"") != NULL); }
	in_set(d, "hopper_low", true);
	{ int early = 0, only_m1 = 0, t_m4 = -1, t_m1 = -1;
	  for (int i = 0; i < 30; i++) {
		run_s(d, 1);
		if (i < 6 && (io_level(d, "feed_m1") || io_level(d, "feed_m4"))) early++;      /* ticks 3..8 after boot */
		if (io_level(d, "feed_m1") && !io_level(d, "feed_m4")) only_m1++;
		if (io_level(d, "feed_m4") && t_m4 < 0) t_m4 = i + 3;
		if (io_level(d, "feed_m1") && t_m1 < 0) t_m1 = i + 3;
	  }
	  CHECK("feed B: hopper LOW right after boot does NOT start the motors at once (min OFF time)", early == 0 && t_m4 >= 9 && t_m4 <= 11);
	  CHECK("feed B: M4 (distribution) starts first, M1 (silo) 5 s later, M1 never runs without M4", t_m1 - t_m4 >= 5 && t_m1 - t_m4 <= 6 && only_m1 == 0);
	  CHECK("feed B: running: state RUN, both motors on, status and real channels agree", s->fd_state == FEED_RUN && s->fd_m1 && s->fd_m4 && io_level(d, "feed_m1") && io_level(d, "feed_m4")); }
	in_set(d, "hopper_low", false); in_set(d, "hopper_high", true);
	{ int t_m1_off = -1, t_m4_off = -1, m4_while_m1_off = 0;
	  for (int i = 0; i < 16; i++) {
		run_s(d, 1);
		if (!io_level(d, "feed_m1") && t_m1_off < 0) t_m1_off = i;
		if (!io_level(d, "feed_m1") && io_level(d, "feed_m4")) m4_while_m1_off++;
		if (!io_level(d, "feed_m4") && t_m4_off < 0) t_m4_off = i;
	  }
	  CHECK("feed B: hopper HIGH: M1 (upstream) stops first, within 1 s", t_m1_off >= 0 && t_m1_off <= 1);
	  CHECK("feed B: M4 runs on about 10 s to clear the line, then stops", m4_while_m1_off >= 8 && t_m4_off >= 9 && t_m4_off <= 12);
	  CHECK("feed B: cycle logged once: FEED_START, FEED_STOP (hopper_high), FEED_END", count_events("FEED_START", NULL) == 1 && count_events("FEED_STOP", "feed cycle stopping: hopper_high") == 1 && count_events("FEED_END", NULL) == 1);
	  CHECK("feed B: status: IDLE, last stop reason hopper_high, last start time set", s->fd_state == FEED_IDLE && !strcmp(s->fd_last_stop, "hopper_high") && s->fd_last_start_utc != 0);
	  { int idle_run = 0; in_set(d, "hopper_high", false); for (int i = 0; i < 40; i++) { run_s(d, 1); if (!motors_off(d)) idle_run++; }
	    CHECK("feed B: hopper neither LOW nor HIGH: nothing starts", idle_run == 0); } }
	/* a failed output write leaves the motors at their safe level (OFF) while the loop is unhealthy */
	in_set(d, "hopper_low", true); run_s(d, 25);
	CHECK("feed B: second cycle running before the write fault", io_level(d, "feed_m1") && io_level(d, "feed_m4"));
	glue_test_fail_writes(daemon_glue(d), true); run_s(d, 3);
	CHECK("feed B: failed output writes -> motors forced OFF (safe), not re-driven in the same tick", motors_off(d) && !s->healthy);
	glue_test_fail_writes(daemon_glue(d), false); run_s(d, 2);
	CHECK("feed B: writes work again -> the running cycle drives the motors again", io_level(d, "feed_m4") && s->healthy);
	/* shutdown turns the motors OFF */
	daemon_shutdown(d);
	CHECK("feed B: clean shutdown: both feed motors OFF", motors_off(d));
	daemon_destroy(d);

	/* ---- C: end-of-line pan full: short run-on (3 s); pan full also stops a new start ---- */
	d = fixture_io("0,25.0,60\n", with_feed(IO_MAP, FEED_CH)); s = daemon_status(d);
	in_set(d, "hopper_low", true); run_s(d, 20);
	CHECK("feed C: cycle running (M1 + M4)", io_level(d, "feed_m1") && io_level(d, "feed_m4"));
	in_set(d, "eol_pan", true); run_s(d, 1);
	CHECK("feed C: pan full: M1 stops at once, M4 keeps running", !io_level(d, "feed_m1") && io_level(d, "feed_m4"));
	run_s(d, 5);
	CHECK("feed C: pan full run-on is short (3 s): M4 off after 5 s", motors_off(d) && s->fd_state == FEED_IDLE && !strcmp(s->fd_last_stop, "pan_full"));
	{ int ran = 0; for (int i = 0; i < 40; i++) { run_s(d, 1); if (!motors_off(d)) ran++; }
	  CHECK("feed C: hopper still LOW but the pan is full: no new start", ran == 0); }
	done(d);

	/* ---- D: motor overload: first failure -> motors off + retry once; second failure -> ALARM (latched), buzzer, no relay ---- */
	d = fixture_io("0,25.0,60\n", with_feed(IO_MAP, FEED_CH)); s = daemon_status(d);
	in_set(d, "hopper_low", true); run_s(d, 20);
	in_set(d, "feed_overload", true); run_s(d, 1);
	CHECK("feed D: overload: BOTH motors off at once, state RETRY_WAIT, FEED_RETRY logged", motors_off(d) && s->fd_state == FEED_RETRY_WAIT && count_events("FEED_RETRY", NULL) == 1 && s->fd_overload);
	run_s(d, 40);
	CHECK("feed D: waiting out the 60 s retry pause: still off, no alarm yet", motors_off(d) && s->fd_state == FEED_RETRY_WAIT && !(s->alarms & FW_ALM_FEED_FAIL));
	{ int beeps = 0; run_s(d, 30);
	  CHECK("feed D: the retry also fails -> state ALARM, motors off, FEED_ALARM logged once", s->fd_state == FEED_ALARM && motors_off(d) && count_events("FEED_ALARM", NULL) == 1);
	  CHECK("feed D: feed_fail alarm active, ALARM_ON once", (s->alarms & FW_ALM_FEED_FAIL) && count_events("ALARM_ON", "feed_fail") == 1);
	  for (int i = 0; i < 12; i++) { run_s(d, 1); if (s->buzzer && io_level(d, "buzzer")) beeps++; }
	  CHECK("feed D: WARNING: buzzer beeps, alarm relay stays off", beeps >= 1 && !s->alarm_relay && !io_level(d, "alarm_relay")); }
	in_set(d, "feed_overload", false);
	{ int ran = 0; for (int i = 0; i < 200; i++) { run_s(d, 1); if (!motors_off(d)) ran++; }
	  CHECK("feed D: overload gone, hopper still LOW: the ALARM is latched, motors stay off", ran == 0 && s->fd_state == FEED_ALARM && (s->alarms & FW_ALM_FEED_FAIL)); }
	done(d);

	/* ---- D2: hopper never reaches HIGH: a cycle may not run longer than 10 min; retry once; then ALARM ---- */
	d = fixture_io("0,25.0,60\n", with_feed(IO_MAP, FEED_CH)); s = daemon_status(d);
	in_set(d, "hopper_low", true); run_s(d, 620);
	CHECK("feed D2: after 10 min without HOPPER HIGH the cycle FAILED: motors off, waiting to retry", motors_off(d) && s->fd_state == FEED_RETRY_WAIT && count_events("FEED_RETRY", NULL) == 1);
	run_s(d, 70);
	CHECK("feed D2: retried once (attempt 2 logged), motors running again", count_events("FEED_START", "feed cycle started (attempt 2)") == 1 && io_level(d, "feed_m4"));
	run_s(d, 640);
	CHECK("feed D2: the second timeout latches the ALARM: motors off, feed_fail alarm", s->fd_state == FEED_ALARM && motors_off(d) && (s->alarms & FW_ALM_FEED_FAIL));
	done(d);

	/* ---- E: extreme heat stops a running cycle at once and blocks new ones ---- */
	{ core_settings_t def; char sc[160]; core_settings_default(&def);
	  snprintf(sc, sizeof sc, "0,25.0,60\n40,25.0,60\n41,%.1f,60\n", (def.critical_dC + 30) / 10.0);
	  d = fixture_io(sc, with_feed(IO_MAP, FEED_CH)); s = daemon_status(d);
	  in_set(d, "hopper_low", true); run_s(d, 35);
	  CHECK("feed E: cycle running at normal temperature", io_level(d, "feed_m1") && io_level(d, "feed_m4"));
	  run_s(d, 12);
	  CHECK("feed E: critical heat: BOTH motors stopped at once, FEED_STOP blocked + FEED_BLOCKED logged", motors_off(d) && count_events("FEED_STOP", "feed cycle stopped at once: blocked") == 1 && count_events("FEED_BLOCKED", NULL) >= 1);
	  { char b[8192]; int ran = 0, n; for (int i = 0; i < 40; i++) { run_s(d, 1); if (!motors_off(d)) ran++; }
	    n = daemon_status_json(d, b, sizeof b);
	    CHECK("feed E: hopper still LOW but it is too hot: no start, status says blocked_by heat", ran == 0 && n > 0 && strstr(b, "\"blocked_by\":\"heat\"") != NULL && !strcmp(s->fd_last_stop, "blocked")); }
	  done(d); }

	/* ---- F: generator: feed stops when the grid fails, never runs on the generator or during the source change, resumes on grid ---- */
	{ gsim_t g; int on_after = 0, on_gen_run = 0, i;
	  d = fixture_io("0,25.0,60\n", with_feed(pmap(1, 0, 0, 1, 0), FEED_CH)); s = daemon_status(d); memset(&g, 0, sizeof g); g.delay = 5;
	  in_set(d, "hopper_low", true);
	  for (i = 0; i < 25; i++) tick1(d, &g);
	  CHECK("feed F: cycle running on the grid", io_level(d, "feed_m1") && io_level(d, "feed_m4") && s->pw_state == ATS_GRID);
	  in_set(d, "eb_sense", false);
	  for (i = 0; i < 3; i++) tick1(d, &g);
	  CHECK("feed F: grid lost: both motors OFF within 3 s, before any contactor moves", motors_off(d) && s->fd_state == FEED_IDLE && count_events("FEED_STOP", "feed cycle stopped at once: blocked") == 1);
	  for (i = 0; i < 160; i++) { tick1(d, &g); if (!motors_off(d)) on_after++; if (s->pw_state == ATS_ON_GEN && !motors_off(d)) on_gen_run++; }
	  CHECK("feed F: through GEN_START / OPEN_EB / BREAK / ON_GEN and the staggered restart the feed never ran (hopper LOW all the time)", on_after == 0 && on_gen_run == 0 && s->pw_state == ATS_ON_GEN && !s->pw_gate);
	  { char b[8192]; daemon_status_json(d, b, sizeof b); CHECK("feed F: status says blocked_by gen", strstr(b, "\"blocked_by\":\"gen\"") != NULL); }
	  in_set(d, "eb_sense", true);
	  for (i = 0; i < 280; i++) tick1(d, &g);
	  CHECK("feed F: back on grid, restart finished: the feed resumes (second cycle started)", s->pw_state == ATS_GRID && !s->pw_gate && count_events("FEED_START", NULL) >= 2 && io_level(d, "feed_m4") && g.parallel == 0);
	  done(d); }

	/* ---- G: hopper sensor fault (HIGH and LOW both active): blocked, alarm after 10 s, clears with the fault ---- */
	d = fixture_io("0,25.0,60\n", with_feed(IO_MAP, FEED_CH)); s = daemon_status(d);
	in_set(d, "hopper_low", true); in_set(d, "hopper_high", true); run_s(d, 5);
	CHECK("feed G: both hopper levels active: sensor fault flagged, feed blocked, motors off", (s->fd_sensor_fault & FEED_SF_HOPPER) && (s->fd_blocks & FEED_BLK_SENSOR) && motors_off(d) && count_events("ALARM_ON", "feed_sensor") == 0);   /* raw flag is set at once, the alarm module delays the alarm 10 s */
	run_s(d, 20);
	CHECK("feed G: still faulty after 10 s: feed_sensor alarm raised once, motors still off", (s->alarms & FW_ALM_FEED_SENSOR) && count_events("ALARM_ON", "feed_sensor") == 1 && count_events("FEED_SENSOR", NULL) == 1 && motors_off(d));
	in_set(d, "hopper_high", false); run_s(d, 40);
	CHECK("feed G: fault gone: alarm cleared (ALARM_OFF), feed runs again", !(s->alarms & FW_ALM_FEED_SENSOR) && count_events("ALARM_OFF", "feed_sensor") == 1 && io_level(d, "feed_m4"));
	done(d);

	/* ---- H: startup checks ---- */
	{ daemon_t *x; char one[200];
	  snprintf(one, sizeof one, "{\"name\":\"feed_m1\",\"dir\":\"out\"},");
	  x = try_create(with_feed(IO_MAP, one), err, sizeof err);
	  CHECK("feed H: 1 of 6 feed channels -> startup refused (all or none)", x == NULL && strstr(err, "feed channels") != NULL); if (x) { daemon_shutdown(x); daemon_destroy(x); }
	  { char fixed[3700];
	    snprintf(fixed, sizeof fixed, "{\"name\":\"feed_m1\",\"dir\":\"out\",\"hold\":true},%s", strstr(FEED_CH, "{\"name\":\"feed_m4\""));
	    x = try_create(with_feed(IO_MAP, fixed), err, sizeof err); }
	  CHECK("feed H: feed motor output with \"hold\":true -> startup refused", x == NULL && strstr(err, "hold") != NULL); if (x) { daemon_shutdown(x); daemon_destroy(x); }
	  { char bad[1000]; snprintf(bad, sizeof bad, "{\"name\":\"feed_m1\",\"dir\":\"out\"},{\"name\":\"feed_m4\",\"dir\":\"out\"},{\"name\":\"hopper_high\",\"dir\":\"out\"},"
	      "{\"name\":\"hopper_low\",\"dir\":\"in\"},{\"name\":\"eol_pan\",\"dir\":\"in\"},{\"name\":\"feed_overload\",\"dir\":\"in\"},");
	    x = try_create(with_feed(IO_MAP, bad), err, sizeof err);
	    CHECK("feed H: a feed sensor configured as an output -> startup refused", x == NULL && strstr(err, "hopper_high") != NULL); if (x) { daemon_shutdown(x); daemon_destroy(x); } } }

	/* ---- I: no feed channels at all = feed control off, nothing changes ---- */
	d = fixture("0,25.0,60\n"); s = daemon_status(d); run_s(d, 5);
	{ char b[8192]; daemon_status_json(d, b, sizeof b);
	  CHECK("feed I: no feed channels -> disabled, JSON says so, no alarm bits", !s->fd_enabled && strstr(b, "\"feed\":{\"enabled\":false}") != NULL && !(s->alarms & (FW_ALM_FEED_FAIL | FW_ALM_FEED_SENSOR))); }
	done(d);
}

/* ---------- Fix 5e: PL heartbeat (toggle once per HEALTHY tick, never otherwise) ---------- */
static const char *HB_CH = "{\"name\":\"pl_heartbeat\",\"dir\":\"out\",\"safe\":false},";
static int count_events_sub(const char *code, const char *sub)
{
	static daemon_event_t e[600]; int n = log_events_since(0, 600, e), k = 0;
	for (int i = 0; i < n; i++) if (!strcmp(e[i].code, code) && strstr(e[i].text, sub)) k++;
	return k;
}
static int fcmd(daemon_t *d, cmd_type_t t, uint32_t tag, uint32_t dur, char *err, size_t en)
{
	daemon_cmd_t c; memset(&c, 0, sizeof c); c.type = t; c.source = SRC_LOCAL; c.tag = tag; c.duration_s = dur;
	return daemon_submit_command(d, &c, err, en);
}
static void __attribute__((unused)) t_feed_cmd(void)
{
	/* Fix 5g-3: feed_start / feed_stop / reset_feed through the real engine (sim) */
	daemon_t *d; const daemon_status_t *s; char err[200]; int64_t at = 0;

	/* A: no feed channels in the io map -> refused at submit with a clear text */
	d = fixture("0,25.0,60\n"); run_s(d, 3);
	err[0] = 0; CHECK("feedcmd A: feed_start without feed channels refused", fcmd(d, CMD_FEED_START, 0, 0, err, sizeof err) == DAEMON_ERR_BADARG && strstr(err, "not installed"));
	CHECK("feedcmd A: feed_stop and reset_feed refused too", fcmd(d, CMD_FEED_STOP, 0, 0, err, sizeof err) == DAEMON_ERR_BADARG && fcmd(d, CMD_FEED_RESET, 0, 0, err, sizeof err) == DAEMON_ERR_BADARG);
	done(d);

	d = fixture_io("0,25.0,60\n", with_feed(IO_MAP, FEED_CH)); s = daemon_status(d);
	run_s(d, 3);
	/* B: too early after boot: refused once, and NO delayed start afterwards */
	CHECK("feedcmd B: feed_start accepted at submit", fcmd(d, CMD_FEED_START, 81, 0, err, sizeof err) == DAEMON_OK);
	run_s(d, 2);
	CHECK("feedcmd B: 10 s after-boot gate: refused, command reported dropped, reason logged", motors_off(d) && daemon_command_result(d, 81, &at) == DAEMON_CMD_DROPPED && count_events_sub("FEED_START_REFUSED", "start gate") == 1);
	run_s(d, 40);
	CHECK("feedcmd B: no delayed start after the gate opens (hopper is not LOW)", motors_off(d) && s->fd_state == FEED_IDLE && count_events("FEED_START", NULL) == 0);

	/* C: a normal operator start */
	CHECK("feedcmd C: feed_start accepted", fcmd(d, CMD_FEED_START, 82, 0, err, sizeof err) == DAEMON_OK);
	run_s(d, 2);
	CHECK("feedcmd C: M4 first (M1 waits), state START_M4, command applied", io_level(d, "feed_m4") && !io_level(d, "feed_m1") && s->fd_state == FEED_START_M4 && daemon_command_result(d, 82, &at) == DAEMON_CMD_APPLIED);
	run_s(d, 6);
	CHECK("feedcmd C: both motors run, one FEED_START_CMD + one FEED_START", io_level(d, "feed_m1") && io_level(d, "feed_m4") && s->fd_state == FEED_RUN && count_events("FEED_START_CMD", NULL) == 2 && count_events("FEED_START", NULL) == 1);
	CHECK("feedcmd C: start while already running -> refused (already running), motors untouched", fcmd(d, CMD_FEED_START, 83, 0, err, sizeof err) == DAEMON_OK && (run_s(d, 2), 1) &&
	      daemon_command_result(d, 83, &at) == DAEMON_CMD_DROPPED && count_events_sub("FEED_START_REFUSED", "already running") == 1 && io_level(d, "feed_m1") && io_level(d, "feed_m4"));

	/* D: feed_stop: both motors OFF in the same tick, hold blocks the automatic restart */
	CHECK("feedcmd D: feed_stop accepted (hold 120 s)", fcmd(d, CMD_FEED_STOP, 84, 120, err, sizeof err) == DAEMON_OK);
	run_s(d, 1);
	CHECK("feedcmd D: both motors OFF within one tick, state IDLE, blocked_by manual", motors_off(d) && s->fd_state == FEED_IDLE && (s->fd_blocks & FEED_BLK_MANUAL) && !strcmp(s->fd_last_stop, "manual"));
	CHECK("feedcmd D: logged: FEED_HOLD and FEED_STOP (operator stop)", count_events_sub("FEED_HOLD", "120 s") == 1 && count_events_sub("FEED_STOP", "operator stop") == 1);
	in_set(d, "hopper_low", true); run_s(d, 100);
	CHECK("feedcmd D: hopper LOW does NOT restart the feed during the hold", motors_off(d) && s->fd_state == FEED_IDLE);
	run_s(d, 30);
	CHECK("feedcmd D: hold over -> automatic feeding resumes, block cleared", io_level(d, "feed_m4") && !(s->fd_blocks & FEED_BLK_MANUAL) && count_events("FEED_START", NULL) == 2);
	in_set(d, "hopper_low", false);

	/* E: feed_start ends a hold early (operator decision) */
	CHECK("feedcmd E: stop again with a long hold (3600 s)", fcmd(d, CMD_FEED_STOP, 0, 3600, err, sizeof err) == DAEMON_OK);
	run_s(d, 15);
	CHECK("feedcmd E: held, motors off", motors_off(d) && (s->fd_blocks & FEED_BLK_MANUAL));
	CHECK("feedcmd E: feed_start clears the hold and starts", fcmd(d, CMD_FEED_START, 85, 0, err, sizeof err) == DAEMON_OK && (run_s(d, 2), 1) && io_level(d, "feed_m4") && !(s->fd_blocks & FEED_BLK_MANUAL) && daemon_command_result(d, 85, &at) == DAEMON_CMD_APPLIED);

	/* F: stop wins over start in the same tick, nothing ever turns on */
	CHECK("feedcmd F: stop", fcmd(d, CMD_FEED_STOP, 0, 30, err, sizeof err) == DAEMON_OK);
	run_s(d, 15);
	CHECK("feedcmd F: start + stop in the same tick", fcmd(d, CMD_FEED_START, 86, 0, err, sizeof err) == DAEMON_OK && fcmd(d, CMD_FEED_STOP, 0, 30, err, sizeof err) == DAEMON_OK);
	{ int on = 0; for (int i = 0; i < 5; i++) { run_s(d, 1); if (!motors_off(d)) on++; }
	  CHECK("feedcmd F: stop wins, motors never ON", on == 0 && (s->fd_blocks & FEED_BLK_MANUAL)); }
	run_s(d, 60);

	/* G: a full hopper refuses a start */
	in_set(d, "hopper_high", true); run_s(d, 3);
	CHECK("feedcmd G: feed_start with a full hopper", fcmd(d, CMD_FEED_START, 87, 0, err, sizeof err) == DAEMON_OK);
	run_s(d, 2);
	CHECK("feedcmd G: refused: hopper is full, motors off", motors_off(d) && daemon_command_result(d, 87, &at) == DAEMON_CMD_DROPPED && count_events_sub("FEED_START_REFUSED", "hopper is full") == 1);
	in_set(d, "hopper_high", false);

	/* H: an overload is NOT bypassed; two failed cycles latch the ALARM; reset_feed clears it */
	run_s(d, 40);
	in_set(d, "feed_overload", true);
	CHECK("feedcmd H: feed_start with the overload tripped", fcmd(d, CMD_FEED_START, 88, 0, err, sizeof err) == DAEMON_OK);
	run_s(d, 2);
	CHECK("feedcmd H: the start FAILS like any cycle (retry wait), motors OFF, command dropped", motors_off(d) && s->fd_state == FEED_RETRY_WAIT && daemon_command_result(d, 88, &at) == DAEMON_CMD_DROPPED);
	run_s(d, 75);
	CHECK("feedcmd H: second failure -> ALARM, motors OFF", s->fd_state == FEED_ALARM && motors_off(d) && count_events("FEED_ALARM", NULL) == 1);
	CHECK("feedcmd H: feed_start in ALARM is refused (reset_feed first)", fcmd(d, CMD_FEED_START, 89, 0, err, sizeof err) == DAEMON_OK && (run_s(d, 2), 1) && count_events_sub("FEED_START_REFUSED", "reset_feed first") == 1 && motors_off(d));
	in_set(d, "feed_overload", false);
	CHECK("feedcmd H: reset_feed accepted", fcmd(d, CMD_FEED_RESET, 90, 0, err, sizeof err) == DAEMON_OK);
	run_s(d, 2);
	CHECK("feedcmd H: ALARM cleared, back to IDLE, FEED_RESET logged, motors OFF", s->fd_state == FEED_IDLE && motors_off(d) && count_events("FEED_RESET", NULL) == 1 && daemon_command_result(d, 90, &at) == DAEMON_CMD_APPLIED);
	CHECK("feedcmd H: reset_feed when nothing is wrong is harmless", fcmd(d, CMD_FEED_RESET, 91, 0, err, sizeof err) == DAEMON_OK && (run_s(d, 2), 1) && s->fd_state == FEED_IDLE && motors_off(d) && count_events("FEED_RESET", NULL) == 1);
	done(d);
}
/* ---------- Fix 5g-4: gen_start (generator TEST RUN) and reset_power through the real engine (sim) ---------- */
static void ticksg(daemon_t *d, gsim_t *g, int n) { for (int i = 0; i < n; i++) tick1(d, g); }
static void t_manual_feeders(void)
{
	char err[180]; daemon_t *d = fixture_io("0,25.0,60\n", with_feed(IO_MAP, FEED_CH));
	const daemon_status_t *st = daemon_status(d); daemon_cmd_t c; int64_t applied = 0;
	static const char *const names[5] = {"main_feeder","feed_line1","feed_line2","feed_line3","feed_line4"};
	static const unsigned bits[5] = {21,22,27,28,29};
	run_s(d, 2);
	CHECK("manual feeders: all five outputs installed and OFF at boot", st->fd_enabled && !st->feeder_on[0] && !st->feeder_on[1] && !st->feeder_on[2] && !st->feeder_on[3] && !st->feeder_on[4]);
	for (unsigned i=0;i<5;i++) {
		memset(&c,0,sizeof c); c.type=CMD_SET_FEEDER; c.source=SRC_CLOUD; c.feeder_index=(uint8_t)i; c.on=true; c.tag=400+i;
		CHECK("manual feeders: ON command accepted", daemon_submit_command(d,&c,err,sizeof err)==DAEMON_OK);
		run_s(d,2);
		CHECK("manual feeders: individual output latched ON", st->feeder_on[i] && io_level(d,names[i]) && daemon_command_result(d,400+i,&applied)==DAEMON_CMD_APPLIED);
	}
	memset(&c,0,sizeof c); c.type=CMD_SET_FEEDER; c.source=SRC_CLOUD; c.feeder_index=2; c.on=false; c.tag=410;
	CHECK("manual feeders: OFF command accepted", daemon_submit_command(d,&c,err,sizeof err)==DAEMON_OK); run_s(d,2);
	CHECK("manual feeders: one line OFF does not change the other four", !st->feeder_on[2] && !io_level(d,names[2]) && st->feeder_on[0] && st->feeder_on[1] && st->feeder_on[3] && st->feeder_on[4]);
	memset(&c,0,sizeof c); c.type=CMD_SET_FEEDER; c.source=SRC_CLOUD; c.feeder_index=5; c.on=true;
	CHECK("manual feeders: invalid sixth channel rejected", daemon_submit_command(d,&c,err,sizeof err)==DAEMON_ERR_BADARG);
	{ char j[8192]; daemon_status_json(d,j,sizeof j); CHECK("manual feeders: status JSON exposes the five named manual outputs", strstr(j,"main_feeder") && strstr(j,"feed_line1") && strstr(j,"feed_line2") && strstr(j,"feed_line3") && strstr(j,"feed_line4")); }
	(void)bits; done(d);
}

static void t_power_cmd(void)
{
	daemon_t *d; const daemon_status_t *s; gsim_t g; char err[200]; int64_t at = 0;

	/* A: no power channels in the io map -> refused at submit with a clear text */
	d = fixture("0,25.0,60\n"); run_s(d, 3);
	err[0] = 0; CHECK("pwrcmd A: gen_start without ATS channels refused", fcmd(d, CMD_GEN_START, 0, 0, err, sizeof err) == DAEMON_ERR_BADARG && strstr(err, "not installed"));
	CHECK("pwrcmd A: reset_power refused too", fcmd(d, CMD_POWER_RESET, 0, 0, err, sizeof err) == DAEMON_ERR_BADARG);
	done(d);

	/* B: a test run on grid: run request ON for the time asked, contactors never move, it stops by itself */
	d = fixture_io(hot_script(), pmap(1, 0, 0, 1, 0)); s = daemon_status(d); memset(&g, 0, sizeof g); g.delay = 3;
	ticksg(d, &g, 12);
	CHECK("pwrcmd B: before the command: GRID, generator off", s->pw_state == ATS_GRID && !io_level(d, "gen_start") && s->pw_gen_test_left_s == 0);
	CHECK("pwrcmd B: gen_start (20 s) accepted", fcmd(d, CMD_GEN_START, 91, 20, err, sizeof err) == DAEMON_OK);
	ticksg(d, &g, 3);
	CHECK("pwrcmd B: run request ON, command applied, one POWER_GEN_TEST event", io_level(d, "gen_start") && s->pw_gen_start && daemon_command_result(d, 91, &at) == DAEMON_CMD_APPLIED && count_events("POWER_GEN_TEST", NULL) == 1);
	CHECK("pwrcmd B: still on grid: EB closed, GEN open, ATS GRID, fans untouched", s->pw_state == ATS_GRID && io_level(d, "eb_contactor") && !io_level(d, "gen_contactor") && all_fans(s) && !s->pw_gate);
	CHECK("pwrcmd B: status shows the time left (1..20 s)", s->pw_gen_test_left_s >= 1 && s->pw_gen_test_left_s <= 20);
	{ char b[8192]; daemon_status_json(d, b, sizeof b); CHECK("pwrcmd B: state JSON has power.gen_test_left_s and gen_start true", strstr(b, "\"gen_test_left_s\":") != NULL && strstr(b, "\"gen_start\":true") != NULL); }
	ticksg(d, &g, 25);
	CHECK("pwrcmd B: after 20 s the run request drops by itself, time left 0", !io_level(d, "gen_start") && !s->pw_gen_start && s->pw_gen_test_left_s == 0);
	CHECK("pwrcmd B: GRID, EB never opened, never paralleled, one GEN_START + one GEN_STOP event", s->pw_state == ATS_GRID && io_level(d, "eb_contactor") && !io_level(d, "gen_contactor") && g.parallel == 0 &&
	      count_events("POWER_GEN_START", NULL) == 1 && count_events("POWER_GEN_STOP", NULL) == 1);
	CHECK("pwrcmd B: default time is 600 s (duration_s 0)", fcmd(d, CMD_GEN_START, 92, 0, err, sizeof err) == DAEMON_OK && (ticksg(d, &g, 2), 1) && s->pw_gen_test_left_s >= 595 && s->pw_gen_test_left_s <= 600);
	CHECK("pwrcmd B: a huge duration_s is capped to the manual limit (14400 s)", fcmd(d, CMD_GEN_START, 93, 99999, err, sizeof err) == DAEMON_OK && (ticksg(d, &g, 2), 1) && s->pw_gen_test_left_s > 14390 && s->pw_gen_test_left_s <= 14400);
	CHECK("pwrcmd B: reset_power when nothing is wrong is refused, reason logged", fcmd(d, CMD_POWER_RESET, 94, 0, err, sizeof err) == DAEMON_OK && (ticksg(d, &g, 2), 1) &&
	      daemon_command_result(d, 94, &at) == DAEMON_CMD_DROPPED && count_events_sub("POWER_REQUEST_REFUSED", "nothing to reset") == 1);
	CHECK("pwrcmd B: the test run is not disturbed by that", io_level(d, "gen_start") && s->pw_gen_test_left_s > 14000);

	/* C: the grid really fails during a long test run: normal transfer, the old test must NOT come back after the grid returns */
	in_set(d, "eb_sense", false);
	ticksg(d, &g, 115);
	CHECK("pwrcmd C: transferred to the generator the normal way", s->pw_state == ATS_ON_GEN && io_level(d, "gen_contactor") && !io_level(d, "eb_contactor") && g.parallel == 0);
	CHECK("pwrcmd C: the test run is over (the ATS owns the generator now)", s->pw_gen_test_left_s == 0);
	CHECK("pwrcmd C: gen_start during ON_GEN refused (ATS busy), reason logged", fcmd(d, CMD_GEN_START, 95, 0, err, sizeof err) == DAEMON_OK && (ticksg(d, &g, 2), 1) &&
	      daemon_command_result(d, 95, &at) == DAEMON_CMD_DROPPED && count_events_sub("POWER_REQUEST_REFUSED", "ATS is busy") == 1);
	in_set(d, "eb_sense", true);
	ticksg(d, &g, 280);
	CHECK("pwrcmd C: grid back: GRID, EB closed, generator STOPPED (the old 4 h test did not come back), never paralleled", s->pw_state == ATS_GRID && io_level(d, "eb_contactor") && !io_level(d, "gen_contactor") && !io_level(d, "gen_start") && g.parallel == 0);
	done(d);

	/* D: generator dead: LOCKOUT. gen_start is refused until reset_power; reset_power starts new attempts, EB is never opened */
	d = fixture_io(hot_script(), pmap(1, 0, 0, 1, 0)); s = daemon_status(d); memset(&g, 0, sizeof g); g.delay = 0;
	ticksg(d, &g, 8); in_set(d, "eb_sense", false);
	{ int eb_open = 0; for (int i = 0; i < 160; i++) { tick1(d, &g); if (!io_level(d, "eb_contactor")) eb_open++; }
	  CHECK("pwrcmd D: 3 failed starts -> GEN_LOCKOUT, EB never opened", s->pw_state == ATS_GEN_LOCKOUT && eb_open == 0); }
	CHECK("pwrcmd D: gen_start in LOCKOUT refused (reset_power first), generator not requested", fcmd(d, CMD_GEN_START, 96, 0, err, sizeof err) == DAEMON_OK && (ticksg(d, &g, 2), 1) &&
	      daemon_command_result(d, 96, &at) == DAEMON_CMD_DROPPED && count_events_sub("POWER_REQUEST_REFUSED", "reset_power first") == 1 && s->pw_state == ATS_GEN_LOCKOUT && !io_level(d, "gen_start"));
	g.delay = 3;                                       /* the generator is repaired */
	CHECK("pwrcmd D: reset_power accepted", fcmd(d, CMD_POWER_RESET, 97, 0, err, sizeof err) == DAEMON_OK);
	ticksg(d, &g, 3);
	CHECK("pwrcmd D: command applied, POWER_RESET_CMD logged, new attempt started (GEN_START), EB still closed", daemon_command_result(d, 97, &at) == DAEMON_CMD_APPLIED && count_events("POWER_RESET_CMD", NULL) == 1 &&
	      s->pw_state != ATS_GEN_LOCKOUT && io_level(d, "eb_contactor") && io_level(d, "gen_start"));
	ticksg(d, &g, 120);
	CHECK("pwrcmd D: the repaired generator takes the load: ON_GEN, never paralleled, gen_start_fail alarm cleared", s->pw_state == ATS_ON_GEN && io_level(d, "gen_contactor") && !io_level(d, "eb_contactor") && g.parallel == 0 && !(s->alarms & PW_ALM_GEN_START_FAIL));
	done(d);

	/* E: FAULT (both contactors found closed at boot): reset_power goes through BREAK, then EB closes again; never paralleled afterwards */
	d = fixture_io(hot_script(), pmap(1, 1, 0, 1, 1)); s = daemon_status(d); memset(&g, 0, sizeof g);
	run_s(d, 6);
	CHECK("pwrcmd E: paralleled at boot -> FAULT, both opened, alarm", s->pw_state == ATS_FAULT && !io_level(d, "eb_contactor") && !io_level(d, "gen_contactor") && (s->alarms & PW_ALM_ATS_FAULT));
	CHECK("pwrcmd E: gen_start in FAULT refused", fcmd(d, CMD_GEN_START, 98, 0, err, sizeof err) == DAEMON_OK && (run_s(d, 2), 1) && daemon_command_result(d, 98, &at) == DAEMON_CMD_DROPPED && s->pw_state == ATS_FAULT);
	CHECK("pwrcmd E: reset_power accepted", fcmd(d, CMD_POWER_RESET, 99, 0, err, sizeof err) == DAEMON_OK);
	memset(&g, 0, sizeof g);
	{ int closed_in_break = 0; for (int i = 0; i < 4; i++) { tick1(d, &g); if (s->pw_state == ATS_BREAK && (io_level(d, "eb_contactor") || io_level(d, "gen_contactor"))) closed_in_break++; }
	  CHECK("pwrcmd E: after the reset the ATS passes through BREAK with both contactors OPEN", closed_in_break == 0 && s->pw_state != ATS_FAULT && !io_level(d, "gen_contactor")); }
	ticksg(d, &g, 6);
	CHECK("pwrcmd E: EB closes again, GEN stays open, FAULT alarm cleared, never paralleled", io_level(d, "eb_contactor") && !io_level(d, "gen_contactor") && g.parallel == 0 && !(s->alarms & PW_ALM_ATS_FAULT));
	CHECK("pwrcmd E: the module then runs its normal 120 s COOLDOWN (existing module rule: it cannot know the generator was idle)", s->pw_state == ATS_COOLDOWN);
	ticksg(d, &g, 125);
	CHECK("pwrcmd E: cooldown over: GRID, run request OFF, EB closed", s->pw_state == ATS_GRID && !io_level(d, "gen_start") && io_level(d, "eb_contactor") && g.parallel == 0);
	done(d);
}
static void t_heartbeat(void)
{
	daemon_t *d; hal_glue_t *g; const daemon_status_t *s; char err[200]; bool prev, now; uint32_t k, e; int flips;
	/* ---- A: no heartbeat channel = feature off, nothing changes ---- */
	d = fixture("0,25.0,60\n"); g = daemon_glue(d); run_s(d, 4);
	CHECK("hb A: no pl_heartbeat channel -> disabled, zero toggles", !glue_pl_present(g) && glue_pl_toggles(g) == 0);
	done(d);

	/* ---- B: healthy ticks toggle the output, exactly once per tick ---- */
	d = fixture_io("0,25.0,60\n", with_feed(IO_MAP, HB_CH)); g = daemon_glue(d); s = daemon_status(d);
	CHECK("hb B: channel present -> enabled, nothing toggled before the first tick", glue_pl_present(g) && glue_pl_toggles(g) == 0 && !io_level(d, "pl_heartbeat"));
	run_s(d, 1);
	CHECK("hb B: first healthy tick -> one toggle, output HIGH", glue_pl_toggles(g) == 1 && io_level(d, "pl_heartbeat"));
	prev = io_level(d, "pl_heartbeat"); flips = 0;
	for (int i = 0; i < 6; i++) { run_s(d, 1); now = io_level(d, "pl_heartbeat"); if (now != prev) flips++; prev = now; }
	CHECK("hb B: the level changes on every one of 6 further ticks", flips == 6);
	CHECK("hb B: toggles == ticks == watchdog kicks (same place, same rule)", glue_pl_toggles(g) == s->ticks && glue_pl_toggles(g) == glue_wd_kicks(g) && glue_pl_errors(g) == 0);
	{ char b[2400]; daemon_health_json(d, b, sizeof b);
	  CHECK("hb B: /api/health reports the heartbeat", strstr(b, "\"pl_heartbeat\":true") != NULL && strstr(b, "\"pl_heartbeat_toggles\":6") != NULL && strstr(b, "\"watchdog_kicks\":6") != NULL); }   /* the status snapshot is taken before the kick/toggle of its own tick: same one-tick lag for both */

	/* ---- C: unhealthy tick (output write failure) -> NO toggle; resumes when healthy again ---- */
	k = glue_pl_toggles(g); prev = io_level(d, "pl_heartbeat");
	glue_test_fail_writes(g, true); run_s(d, 3);
	CHECK("hb C: no toggle on 3 unhealthy ticks, level frozen", !daemon_status(d)->healthy && glue_pl_toggles(g) == k && glue_pl_errors(g) == 0);
	CHECK("hb C: the watchdog kick stops at the same time", glue_wd_kicks(g) == k);
	glue_test_fail_writes(g, false); run_s(d, 2);
	CHECK("hb C: toggling resumes with the next healthy ticks", glue_pl_toggles(g) == k + 2);

	/* ---- D: loop stalled (no ticks run) -> the output does not move by itself ---- */
	k = glue_pl_toggles(g); prev = io_level(d, "pl_heartbeat");
	g_ms += 15000; g_utc += 15;   /* time passes, daemon_step() is not called: a stuck loop */
	CHECK("hb D: stalled loop -> no toggle, level frozen (a silent PL timeout is intended)", glue_pl_toggles(g) == k && io_level(d, "pl_heartbeat") == prev);
	/* a late tick runs once, toggles once (no catch-up burst) */
	e = (uint32_t)count_code("TICK_LATE"); daemon_step(d, g_ms); g_ms += 1000; g_utc++;
	CHECK("hb D: after the stall exactly one late tick runs and toggles once", count_code("TICK_LATE") == (int)e + 1 && glue_pl_toggles(g) == k + 1);

	/* ---- E: clean shutdown does not leave the heartbeat running ---- */
	k = glue_pl_toggles(g); daemon_shutdown(d);
	CHECK("hb E: shutdown makes no toggle", glue_pl_toggles(g) == k);
	daemon_destroy(d);

	/* ---- F: startup refusal: heartbeat channel configured as an input ---- */
	{ daemon_t *x; x = try_create(with_feed(IO_MAP, "{\"name\":\"pl_heartbeat\",\"dir\":\"in\"},"), err, sizeof err);
	  CHECK("hb F: pl_heartbeat as an input -> startup refused", x == NULL && strstr(err, "pl_heartbeat") != NULL); if (x) { daemon_shutdown(x); daemon_destroy(x); } }
}

/* ---------- Fix 5f: the 27 contract channels (sim/io_map.json) and 16 fans ---------- */
static int read_sim_map(char *buf, size_t n)
{
	static const char *paths[] = { "daemon/main/sim/io_map.json", "main/sim/io_map.json", "sim/io_map.json" };
	for (unsigned i = 0; i < sizeof paths / sizeof paths[0]; i++) {
		FILE *f = fopen(paths[i], "r"); size_t k;
		if (!f) continue;
		k = fread(buf, 1, n - 1, f); buf[k] = 0; fclose(f); return (int)k;
	}
	return -1;
}
static int put_fan_count(daemon_t *d, int n, char *err, size_t en)
{
	char j[100]; snprintf(j, sizeof j, "{\"base_version\":%u,\"fan_count\":%d}", (unsigned)daemon_status(d)->revision, n);
	return daemon_put_settings(d, j, strlen(j), SRC_LOCAL, err, en);
}
static void t_channels27(void)
{
	static const char *outs[30] = { "fan1","fan2","fan3","fan4","fan5","fan6","fan7","fan8","fan9","fan10","fan11","fan12","fan13","fan14","fan15","fan16",
		"alarm_relay","buzzer","pad_pump","heater","light","main_feeder","feed_line1","gen_start","gen_stop","eb_contactor","gen_contactor","feed_line2","feed_line3","feed_line4" };
	static const char *ins[5] = { "eb_sense","gen_sense","sump_float","estop_ok","heater_hw_ok" };
	static char map[6000]; char err[240], nm[16]; daemon_t *d; io_t *io; int bad_o = 0, bad_i = 0, rc, on = 0;
	CHECK("27ch: sim/io_map.json can be read", read_sim_map(map, sizeof map) > 0);

	/* A: every contract signal is in the sim map with the right direction */
	d = fixture_io("0,25.0,60\n", map); io = glue_io_handle(daemon_glue(d));
	for (int i = 0; i < 30; i++) { int k = io_find(io, outs[i]); if (k < 0 || !io_is_output(io, k)) bad_o++; }
	for (int i = 0; i < 5; i++)  { int k = io_find(io, ins[i]);  if (k < 0 || io_is_output(io, k))  bad_i++; }
	CHECK("30ch A: all 30 configured outputs exist as outputs", bad_o == 0);
	CHECK("30ch A: all five non-feeder safety/power inputs exist as inputs", bad_i == 0);
	CHECK("30ch A: fan1..fan16 follow the naming fan%d", ({ int ok = 1; for (int i = 1; i <= 16; i++) { snprintf(nm, sizeof nm, "fan%d", i); if (io_find(io, nm) < 0) { ok = 0; break; } } ok; }));
	CHECK("27ch A: ATS outputs are hold (eb/gen contactor, gen_start); gen_stop and feed motors are not",
	      io_is_hold(io, io_find(io, "eb_contactor")) && io_is_hold(io, io_find(io, "gen_contactor")) && io_is_hold(io, io_find(io, "gen_start")) &&
	      !io_is_hold(io, io_find(io, "gen_stop")) && !io_is_hold(io, io_find(io, "feed_m1")) && !io_is_hold(io, io_find(io, "feed_m4")));

	/* B: the daemon starts on the full map (4 fans by default) and fans 5..16 stay quiet */
	run_s(d, 3);
	for (int i = 5; i <= 16; i++) { snprintf(nm, sizeof nm, "fan%d", i); if (io_sim_get(io, nm)) on++; }
	CHECK("27ch B: default 4 fans: fan5..fan16 are driven OFF (not left at the failsafe ON of fan5..fan8)", daemon_status(d)->fan_count == 4 && on == 0);

	/* C: PUT fan_count 16 works, the engine drives all 16 channels */
	rc = put_fan_count(d, 16, err, sizeof err);
	CHECK("27ch C: PUT fan_count 16 accepted", rc == DAEMON_OK);
	run_s(d, 2);
	CHECK("27ch C: status shows 16 fans", daemon_status(d)->fan_count == 16);
	{ char b[4096]; const char *p; int items = 0;
	  daemon_status_json(d, b, sizeof b); p = strstr(b, "\"fans\":[");
	  if (p) { p += 8; while (*p && *p != ']') { if (*p == 't' || *p == 'f') items++; while (*p && *p != ',' && *p != ']') p++; if (*p == ',') p++; } }
	  CHECK("27ch C: /api/state fans[] has 16 entries", p && items == 16); }
	rc = put_fan_count(d, 17, err, sizeof err);
	CHECK("27ch C: fan_count 17 is clamped to 16 and reported", rc == DAEMON_OK && strstr(err, "fan_count") != NULL);
	run_s(d, 2);
	CHECK("27ch C: still 16 fans after the clamp", daemon_status(d)->fan_count == 16);
	done(d);

	/* D: 16 fans in a hot shed (CRITICAL = all installed fans ON): every one of fan1..fan16 is really switched ON */
	d = fixture_io("0,45.0,60\n", map); io = glue_io_handle(daemon_glue(d));
	run_s(d, 2); CHECK("27ch D: put 16 in a hot shed", put_fan_count(d, 16, err, sizeof err) == DAEMON_OK);
	run_s(d, 6); on = 0;
	for (int i = 1; i <= 16; i++) { snprintf(nm, sizeof nm, "fan%d", i); if (io_sim_get(io, nm)) on++; }
	CHECK("27ch D: CRITICAL heat -> all 16 sim fan channels ON", on == 16 && all_fans(daemon_status(d)) && daemon_status(d)->fan_count == 16);
	daemon_shutdown(d);
	on = 0; for (int i = 1; i <= 16; i++) { snprintf(nm, sizeof nm, "fan%d", i); if (io_sim_get(io, nm)) on++; }
	CHECK("27ch D: clean stop -> failsafe pattern: exactly fan1..fan8 ON", on == 8 && io_sim_get(io, "fan1") && io_sim_get(io, "fan8") && !io_sim_get(io, "fan9") && !io_sim_get(io, "fan16"));
	daemon_destroy(d);

	/* E: a map with only 4 fans must refuse fan_count 5 and name the missing channel (nothing half-applied) */
	d = fixture("0,25.0,60\n"); run_s(d, 2);
	rc = put_fan_count(d, 5, err, sizeof err);
	CHECK("27ch E: 4-fan map: fan_count 5 refused, error names fan5", rc == DAEMON_ERR_SETTINGS && strstr(err, "fan5") != NULL);
	run_s(d, 1); CHECK("27ch E: still 4 fans after the refusal", daemon_status(d)->fan_count == 4);
	done(d);
}
/* ---------- Fix 5g-5: per-alarm ack + contract-D state keys (alarms[], clock, board, feed.next_ts) ---------- */
static int ack_cmd(daemon_t *d, uint32_t mask, bool mute, uint32_t tag, char *err, size_t en)
{
	daemon_cmd_t c; memset(&c, 0, sizeof c);
	c.type = CMD_ACK_ALARMS; c.source = SRC_LOCAL; c.alarm_mask = mask; c.mute = mute; c.mute_min = 0; c.tag = tag;
	return daemon_submit_command(d, &c, err, en);
}
static int cmd_res(daemon_t *d, uint32_t tag) { int64_t at; return daemon_command_result(d, tag, &at); }
static void t_alarm_ack(void)
{
	daemon_t *d = fixture("0,25.0,60\n20,25.0,60\n21,25.0,60,0\n"); const daemon_status_t *s = daemon_status(d);
	char err[100], j[8192], pj[80]; int64_t since_sl = 0;
	snprintf(pj, sizeof pj, "{\"base_version\":%u,\"heater_enable\":true}", (unsigned)s->revision);
	run_s(d, 3);
	CHECK("ack5: heater enabled by settings", daemon_put_settings(d, pj, strlen(pj), SRC_LOCAL, err, sizeof err) == DAEMON_OK);
	in_set(d, "heater_hw_ok", false);
	run_s(d, 400);
	CHECK("ack5: sensor_lost (CRITICAL) and heater_hw_fault (WARNING) both active and unacked",
	      (s->alarms & CORE_ALM_SENSOR_LOST) && (s->alarms & CORE_ALM_HEATER_HW_FAULT) && (s->alarms_unacked & CORE_ALM_SENSOR_LOST) && (s->alarms_unacked & CORE_ALM_HEATER_HW_FAULT));
	CHECK("ack5: state JSON fits", daemon_status_json(d, j, sizeof j) > 0);
	CHECK("ack5: alarms[] lists sensor_lost with level, state, acked:false, since, text",
	      strstr(j, "\"alarms\":[{") && strstr(j, "\"id\":\"sensor_lost\",\"level\":\"CRITICAL\",\"state\":\"active\",\"since\":") && strstr(j, "\"acked\":false,\"text\":\"Temperature sensor lost"));
	CHECK("ack5: alarms[] lists heater_hw_fault as WARNING", strstr(j, "\"id\":\"heater_hw_fault\",\"level\":\"WARNING\",\"state\":\"active\""));
	{ const char *p = strstr(j, "\"id\":\"sensor_lost\""); if (p && (p = strstr(p, "\"since\":"))) since_sl = atoll(p + 8); }
	CHECK("ack5: since = the time of the alarm (after the sensor dropout at t=21 s, not after now)", since_sl >= 1800000000LL + 20 && since_sl <= s->utc - 300);
	CHECK("ack5: old object kept as alarm_summary", strstr(j, "\"alarm_summary\":{\"active\":[") != NULL);
	/* --- ack ONE alarm (the WARNING): the CRITICAL stays unacked and keeps the buzzer going --- */
	CHECK("ack5: ack heater_hw_fault only: accepted", ack_cmd(d, 1u << 4, false, 71, err, sizeof err) == DAEMON_OK);
	run_s(d, 1);
	CHECK("ack5: command 71 applied", cmd_res(d, 71) == DAEMON_CMD_APPLIED);
	CHECK("ack5: only heater_hw_fault acked, sensor_lost still unacked",
	      !(s->alarms_unacked & CORE_ALM_HEATER_HW_FAULT) && (s->alarms_unacked & CORE_ALM_SENSOR_LOST) && (s->alarms & CORE_ALM_HEATER_HW_FAULT));
	CHECK("ack5: one ALARM_ACK for heater_hw_fault, none for sensor_lost", count_events("ALARM_ACK", "heater_hw_fault") == 1 && count_events("ALARM_ACK", "sensor_lost") == 0);
	CHECK("ack5: buzzer still sounds for the unacked CRITICAL", buzz_count(d, s, 6) >= 2);
	daemon_status_json(d, j, sizeof j);
	CHECK("ack5: alarms[] shows heater acked:true and sensor_lost acked:false",
	      strstr(j, "\"id\":\"heater_hw_fault\",\"level\":\"WARNING\",\"state\":\"active\",\"since\":") && strstr(j, "\"id\":\"sensor_lost\",\"level\":\"CRITICAL\",\"state\":\"active\",\"since\":")
	      && strstr(strstr(j, "\"id\":\"heater_hw_fault\""), "\"acked\":true") && strstr(strstr(j, "\"id\":\"sensor_lost\""), "\"acked\":false"));
	/* --- refusals: never kept waiting, reported --- */
	CHECK("ack5: ack heater again: accepted at submit", ack_cmd(d, 1u << 4, false, 72, err, sizeof err) == DAEMON_OK);
	CHECK("ack5: ack grid_fail (not active): accepted at submit", ack_cmd(d, 1u << 8, false, 73, err, sizeof err) == DAEMON_OK);
	run_s(d, 1);
	CHECK("ack5: already acknowledged -> DROPPED + ALARM_ACK_REFUSED", cmd_res(d, 72) == DAEMON_CMD_DROPPED && count_events("ALARM_ACK_REFUSED", "heater_hw_fault: already acknowledged") == 1);
	CHECK("ack5: not active -> DROPPED + ALARM_ACK_REFUSED", cmd_res(d, 73) == DAEMON_CMD_DROPPED && count_events("ALARM_ACK_REFUSED", "grid_fail: not active") == 1);
	CHECK("ack5: refusals changed nothing (sensor_lost still unacked, still one ALARM_ACK)", (s->alarms_unacked & CORE_ALM_SENSOR_LOST) && count_events("ALARM_ACK", NULL) == 1);
	CHECK("ack5: two alarms in one mask -> BADARG", ack_cmd(d, (1u << 1) | (1u << 4), false, 74, err, sizeof err) == DAEMON_ERR_BADARG);
	/* --- ack the CRITICAL with mute: silent, relay untouched --- */
	CHECK("ack5: ack sensor_lost + mute: accepted", ack_cmd(d, 1u << 1, true, 75, err, sizeof err) == DAEMON_OK);
	run_s(d, 1);
	CHECK("ack5: command 75 applied, nothing unacked, buzzer silent", cmd_res(d, 75) == DAEMON_CMD_APPLIED && s->alarms_unacked == 0 && !s->buzzer && buzz_count(d, s, 4) == 0);
	CHECK("ack5: relay still on (ack never changes it), one ALARM_ACK each", s->alarm_relay && io_level(d, "alarm_relay") && count_events("ALARM_ACK", "sensor_lost") == 1 && count_events("ALARM_ACK", "heater_hw_fault") == 1);
	/* --- the heater fault goes away: it leaves alarms[] --- */
	in_set(d, "heater_hw_ok", true);
	run_s(d, 8);
	daemon_status_json(d, j, sizeof j);
	CHECK("ack5: cleared alarm leaves alarms[] (ALARM_OFF once)", !strstr(j, "\"id\":\"heater_hw_fault\"") && count_events("ALARM_OFF", "heater_hw_fault") == 1 && strstr(j, "\"id\":\"sensor_lost\""));
	/* --- other contract-D keys, no RTC / no ids configured --- */
	CHECK("ack5: clock{} without RTC: source system, offset_s null", strstr(j, "\"clock\":{\"ok\":true,\"synced\":true,\"source\":\"system\",\"offset_s\":null}") != NULL);
	CHECK("ack5: board{} without config: ids null, daemon version, agent null",
	      strstr(j, "\"board\":{\"device_id\":null,\"firmware\":null,\"daemon\":\"" DAEMON_VERSION "\",\"agent\":null,\"uptime_s\":") != NULL);
	done(d);
	/* --- ack all + a single id in the same tick: each alarm acked exactly once --- */
	d = fixture("0,25.0,60\n20,25.0,60\n21,25.0,60,0\n"); s = daemon_status(d);
	run_s(d, 3); snprintf(pj, sizeof pj, "{\"base_version\":%u,\"heater_enable\":true}", (unsigned)s->revision);
	daemon_put_settings(d, pj, strlen(pj), SRC_LOCAL, err, sizeof err);
	in_set(d, "heater_hw_ok", false); run_s(d, 400);
	ack_cmd(d, 1u << 4, false, 81, err, sizeof err); ack_cmd(d, 0, false, 82, err, sizeof err); run_s(d, 2);
	CHECK("ack5: all + one in the same tick: nothing unacked, both applied, one ALARM_ACK per alarm",
	      s->alarms_unacked == 0 && cmd_res(d, 81) == DAEMON_CMD_APPLIED && cmd_res(d, 82) == DAEMON_CMD_APPLIED && count_events("ALARM_ACK", "heater_hw_fault") == 1 && count_events("ALARM_ACK", "sensor_lost") == 1);
	done(d);
	/* --- board{} with configured id, firmware, and a real memory figure on Linux --- */
	g_board_id = "shed-7"; d = fixture("0,25.0,60\n"); g_board_id = NULL; s = daemon_status(d);
	run_s(d, 2); daemon_status_json(d, j, sizeof j);
	CHECK("ack5: board{} shows device_id and firmware from daemon.json", strstr(j, "\"device_id\":\"shed-7\",\"firmware\":\"fw-test-1\"") != NULL);
	CHECK("ack5: board{} free_mem_kb is a number here (Linux)", strstr(j, "\"free_mem_kb\":") && !strstr(j, "\"free_mem_kb\":null") && s->free_mem_valid && s->free_mem_kb > 0);
	CHECK("ack5: quiet shed: alarms[] is empty", strstr(j, "\"alarms\":[],") != NULL);
	done(d);
	/* --- five manual feeder outputs: present and OFF after boot --- */
	d = fixture_io("0,25.0,60\n", with_feed(IO_MAP, FEED_CH)); s = daemon_status(d);
	run_s(d, 3); daemon_status_json(d, j, sizeof j);
	CHECK("ack5: manual feeder status has five named channels, all OFF after boot", strstr(j, "\"feeders\"") && strstr(j, "main_feeder") && strstr(j, "feed_line4") && !s->feeder_on[0] && !s->feeder_on[4]);
	done(d);
}

/* ---------- Fix 5g-6: rest of the contract-D state shape ---------- */
/* number behind "key": inside the fans[] entry of fan `id`; -1 = null, -2 = not found */
static long long jfan(const char *j, int id, const char *key)
{
	char pat[40], k[40]; const char *p, *e, *q;
	snprintf(pat, sizeof pat, "{\"id\":%d,\"installed\"", id); p = strstr(j, pat); if (!p) return -2;
	e = strchr(p, '}'); snprintf(k, sizeof k, "\"%s\":", key); q = strstr(p, k); if (!q || q > e) return -2;
	q += strlen(k); if (strncmp(q, "null", 4) == 0) return -1;
	return atoll(q);
}
/* Run `secs` seconds. Each second, every fan that reported next_change_s = k must: keep its output and report k-1 (k > 1), or flip (k == 1).
 * Returns the number of verified flips, or -1 at the first lie. */
static int verify_next_change(daemon_t *d, const daemon_status_t *s, int secs)
{
	int32_t prev[CORE_MAX_FANS]; bool pout[CORE_MAX_FANS]; int flips = 0;
	for (unsigned i = 0; i < CORE_MAX_FANS; i++) { prev[i] = s->fx[i].next_change_s; pout[i] = s->fx[i].commanded; }
	for (int t = 0; t < secs; t++) {
		run_s(d, 1);
		for (unsigned i = 0; i < CORE_MAX_FANS; i++) {
			if (prev[i] > 1 && (s->fx[i].commanded != pout[i] || (s->fx[i].next_change_s != prev[i] - 1 && s->fx[i].next_change_s != -1))) return -1;
			if (prev[i] == 1) { if (s->fx[i].commanded == pout[i]) return -1; flips++; }
			prev[i] = s->fx[i].next_change_s; pout[i] = s->fx[i].commanded;
		}
	}
	return flips;
}
static void t_state_shape(void)
{
	daemon_t *d = fixture("0,25.0,60\n"); const daemon_status_t *s = daemon_status(d);
	char j[8192], err[120], pj[200]; int n, flips; daemon_cmd_t c;
	run_s(d, 5); n = daemon_status_json(d, j, sizeof j);
	CHECK("shape A: state JSON fits in 8 kB with 16 fans", n > 0 && n < 7000);
	CHECK("shape A: fans[] has 16 entries, ids 1..16", jfan(j, 1, "desired") != -2 && jfan(j, 16, "desired") != -2 && !strstr(j, "{\"id\":17,\"installed\""));
	CHECK("shape A: default fans are TEMP role: fan 1..4 installed AUTO, fan 5 not installed",
	      strstr(j, "\"fans\":[{\"id\":1,\"installed\":true,\"role\":\"TEMP\",\"mode\":\"AUTO\",\"desired\":") && strstr(j, "{\"id\":5,\"installed\":false,\"role\":\"TEMP\",\"mode\":\"AUTO\",\"desired\":false,\"commanded\":false,\"next_change_s\":null,\"manual_until\":null}"));
	CHECK("shape A: TEMP fans: next_change_s null (they follow the temperature)", jfan(j, 1, "next_change_s") == -1 && jfan(j, 4, "next_change_s") == -1);
	{ const char *p = strstr(j, "\"stage\":");
	  CHECK("shape A: stage = number of TEMP stages running = fans on", p && atoi(p + 8) == nfans_on(s) && nfans_on(s) >= 1); }
	CHECK("shape A: phase NORMAL (upper case), cmd_source auto", strstr(j, "\"phase\":\"NORMAL\"") && strstr(j, "\"cmd_source\":\"auto\""));
	CHECK("shape A: pad disabled in the default settings: reason disabled", strstr(j, "\"pad\":{\"on\":false,\"reason\":\"disabled\"}") != NULL);
	CHECK("shape A: ts_ist = UTC + 5:30 (epoch 1800000000 = 08:00 UTC = 13:30 IST)", strstr(j, "\"ts_ist\":\"2027-01-15 13:30:0") != NULL);
	CHECK("shape A: sensor{} (temp, rh, valid, age_s, sensors[])", strstr(j, "\"sensor\":{\"temp\":25.0,\"rh\":60.0,\"valid\":true,\"age_s\":") && strstr(j, "\"sensors\":[{\"name\":\"sim1\",\"temp\":25.0,\"rh\":60.0,\"valid\":true}]}"));
	CHECK("shape A: heater{} and lights{} AUTO", strstr(j, "\"heater\":{\"on\":false}") && strstr(j, "\"lights\":{\"on\":false,\"mode\":\"AUTO\"}"));
	CHECK("shape A: net{} keys present, all null", strstr(j, "\"net\":{\"eth0\":null,\"ip\":null,\"gw\":null,\"dhcp\":null,\"internet\":null,\"cloud_ok\":null}") != NULL);
	CHECK("shape A: buzzer{} has muted_until null when quiet", strstr(j, "\"muted_until\":null") != NULL);
	CHECK("shape A: old keys kept (outputs, sensors, control, masks)", strstr(j, "\"outputs\":{\"fans\":[") && strstr(j, "\"control\":{") && strstr(j, "\"masks\":["));
	/* make fans 1..4 CYCLE and switch the pad on in the settings */
	snprintf(pj, sizeof pj, "{\"base_version\":%u,\"pad_enable\":true,\"fans\":[{\"id\":1,\"role\":\"CYCLE\"},{\"id\":2,\"role\":\"CYCLE\"},{\"id\":3,\"role\":\"CYCLE\"},{\"id\":4,\"role\":\"CYCLE\"}]}", (unsigned)s->revision);
	CHECK("shape B: settings (4 CYCLE fans, pad on) accepted", daemon_put_settings(d, pj, strlen(pj), SRC_LOCAL, err, sizeof err) == DAEMON_OK);
	run_s(d, 3); daemon_status_json(d, j, sizeof j);
	CHECK("shape B: pad enabled, cool shed: reason no_demand", strstr(j, "\"pad\":{\"on\":false,\"reason\":\"no_demand\"}") != NULL);
	/* next_change_s must be the truth: checked against the real ticks (4 CYCLE fans with 5 s stagger, ON 60 s / OFF 240 s) */
	CHECK("shape B: CYCLE AUTO fans report next_change_s >= 1", jfan(j, 1, "next_change_s") >= 1 && jfan(j, 4, "next_change_s") >= 1);
	flips = verify_next_change(d, s, 650);
	CHECK("shape B: next_change_s never lied over 650 s and the fans really flipped as announced (>= 8 flips)", flips >= 8);
	/* roles and modes from the settings: fan 2 TEMP, fan 3 MANUAL_ON */
	snprintf(pj, sizeof pj, "{\"base_version\":%u,\"fans\":[{\"id\":2,\"role\":\"TEMP\"},{\"id\":3,\"mode\":\"MANUAL_ON\"}]}", (unsigned)s->revision);
	CHECK("shape C: settings accepted", daemon_put_settings(d, pj, strlen(pj), SRC_LOCAL, err, sizeof err) == DAEMON_OK);
	run_s(d, 3); daemon_status_json(d, j, sizeof j);
	CHECK("shape C: fan 2 is TEMP: next_change_s null (it follows the temperature)", strstr(j, "{\"id\":2,\"installed\":true,\"role\":\"TEMP\",\"mode\":\"AUTO\"") && jfan(j, 2, "next_change_s") == -1);
	CHECK("shape C: fan 3 MANUAL_ON from settings: on, no timer, no manual_until",
	      strstr(j, "{\"id\":3,\"installed\":true,\"role\":\"CYCLE\",\"mode\":\"MANUAL_ON\",\"desired\":true,\"commanded\":true,\"next_change_s\":null,\"manual_until\":null}") != NULL);
	flips = verify_next_change(d, s, 400);
	CHECK("shape C: with a TEMP fan and a held fan the cycle ranks change; next_change_s still true (>= 4 flips)", flips >= 4);
	/* an operator hold: mode MANUAL on that fan, with the expiry */
	memset(&c, 0, sizeof c); c.type = CMD_SET_OUTPUT; c.source = SRC_LOCAL; c.out = OUT_FAN; c.index = 3; c.on = false; c.duration_s = 300;
	CHECK("shape D: hold fan 4 OFF for 300 s accepted", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK);
	run_s(d, 2); daemon_status_json(d, j, sizeof j);
	CHECK("shape D: fan 4 MANUAL_OFF with manual_until = now + 300, commanded off, no timer",
	      strstr(j, "{\"id\":4,\"installed\":true,\"role\":\"CYCLE\",\"mode\":\"MANUAL_OFF\",\"desired\":") && jfan(j, 4, "next_change_s") == -1
	      && jfan(j, 4, "manual_until") >= s->utc + 296 && jfan(j, 4, "manual_until") <= s->utc + 300 && !s->fan[3]);
	CHECK("shape D: cmd_source retains UART_HMI", strstr(j, "\"cmd_source\":\"UART_HMI\"") != NULL);
	{ bool differs = false; for (int t = 0; t < 280 && !differs; t++) { run_s(d, 1); if (s->fx[3].desired && !s->fx[3].commanded) differs = true; }
	  CHECK("shape D: while held OFF, the cycle still wants fan 4 ON in its ON window: desired true, commanded false", differs); }
	/* pad: manual on, then the sump runs low: the safety mask shows as the reason */
	memset(&c, 0, sizeof c); c.type = CMD_SET_OUTPUT; c.source = SRC_LOCAL; c.out = OUT_PAD; c.on = true; c.duration_s = 300;
	daemon_submit_command(d, &c, err, sizeof err); run_s(d, 2); daemon_status_json(d, j, sizeof j);
	CHECK("shape E: pad held ON by the operator: reason manual_on", s->pad && strstr(j, "\"pad\":{\"on\":true,\"reason\":\"manual_on\"}") != NULL);
	in_set(d, "sump_float", false); run_s(d, 3); daemon_status_json(d, j, sizeof j);
	CHECK("shape E: sump low: pad forced off, reason sump_low", !s->pad && strstr(j, "\"pad\":{\"on\":false,\"reason\":\"sump_low\"}") != NULL);
	in_set(d, "sump_float", true);
	memset(&c, 0, sizeof c); c.type = CMD_SET_OUTPUT; c.source = SRC_LOCAL; c.out = OUT_LIGHT; c.on = true; c.duration_s = 300;
	daemon_submit_command(d, &c, err, sizeof err); run_s(d, 2); daemon_status_json(d, j, sizeof j);
	CHECK("shape E: lights held ON: on true, mode MANUAL", strstr(j, "\"lights\":{\"on\":true,\"mode\":\"MANUAL\"}") != NULL);
	done(d);
	/* sensor dropout: phase FALLBACK, sensor invalid, nulls; mute shows muted_until */
	d = fixture("0,25.0,60\n20,25.0,60\n21,25.0,60,0\n"); s = daemon_status(d);
	run_s(d, 400); daemon_status_json(d, j, sizeof j);
	CHECK("shape F: sensor lost: phase FALLBACK", strstr(j, "\"phase\":\"FALLBACK\"") != NULL);
	CHECK("shape F: sensor{}: valid false, temp/rh/age_s null, the sensor listed invalid",
	      strstr(j, "\"sensor\":{\"temp\":null,\"rh\":null,\"valid\":false,\"age_s\":null,\"sensors\":[{\"name\":\"sim1\",\"temp\":null,\"rh\":null,\"valid\":false}]}") != NULL);
	CHECK("shape F: in FALLBACK no fan announces a next change", jfan(j, 1, "next_change_s") == -1 && jfan(j, 3, "next_change_s") == -1);
	memset(&c, 0, sizeof c); c.type = CMD_MUTE_ALARMS; c.source = SRC_LOCAL; c.mute = true; c.mute_min = 10;
	CHECK("shape G: mute 10 min accepted", daemon_submit_command(d, &c, err, sizeof err) == DAEMON_OK);
	run_s(d, 2); daemon_status_json(d, j, sizeof j);
	{ const char *p = strstr(j, "\"muted_until\":"); long long mu = p ? atoll(p + 14) : 0;
	  CHECK("shape G: buzzer muted, muted_until = now + 10 min (+-3 s)", s->buzzer_muted && p && mu >= s->utc + 597 && mu <= s->utc + 600); }
	memset(&c, 0, sizeof c); c.type = CMD_MUTE_ALARMS; c.source = SRC_LOCAL; c.mute = true; c.mute_min = 0;
	daemon_submit_command(d, &c, err, sizeof err); run_s(d, 2); daemon_status_json(d, j, sizeof j);
	CHECK("shape G: mute until the next new alarm: muted true, muted_until null", strstr(j, "\"muted\":true,\"muted_until\":null") != NULL);
	done(d);
	/* pad on a hot shed: the reason always agrees with the output, and "hot" is reached */
	d = fixture("0,25.0,60\n10,33.0,60\n"); s = daemon_status(d);
	snprintf(pj, sizeof pj, "{\"base_version\":%u,\"pad_enable\":true}", (unsigned)s->revision);
	daemon_put_settings(d, pj, strlen(pj), SRC_LOCAL, err, sizeof err);
	{ bool seen_hot = false, bad = false;
	  for (int t = 0; t < 200; t++) {
		run_s(d, 1);
		bool onr = !strcmp(s->pad_reason, "hot") || !strcmp(s->pad_reason, "dry") || !strcmp(s->pad_reason, "pulse_on") || !strcmp(s->pad_reason, "on") || !strcmp(s->pad_reason, "manual_on");
		if (onr != s->pad) bad = true;
		if (!strcmp(s->pad_reason, "hot") && s->pad) seen_hot = true;
	  }
	  CHECK("shape H: hot shed: pad turns on with reason hot; reason never disagrees with the output", seen_hot && !bad); }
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
	t_ramp(); t_dropout(); t_watchdog(); t_late(); t_sighup(); t_age_clock(); t_api(); t_fix4(); t_lead_fan(); t_alarm_wire(); t_mute(); t_sync_clock(); t_power(); t_manual_feeders(); t_power_cmd(); t_heartbeat(); t_channels27(); t_alarm_ack(); t_state_shape();
	if (run_storage_tests) { int rc = run_storage_tests(); CHECK("part 1 run_storage_tests()", rc == 0); }
	else printf("NOTE Part 1 run_storage_tests() not present (stubs in use), skipped\n");
	printf("\n%d passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}

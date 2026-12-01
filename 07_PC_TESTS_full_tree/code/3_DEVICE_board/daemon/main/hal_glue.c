#define _POSIX_C_SOURCE 200809L
/* hal_glue.c - the ONLY file that talks to the real HAL (headers in daemon/hal).
 * Real HAL API used: io_open/io_find/io_set/io_get/io_all_safe/io_close, vsensor_load/get/free,
 * mb_load_config/mb_open/mb_poll/mb_close, clock_init/clock_update, wd_open/wd_kick/wd_close,
 * json_load/jget/cfg_*. Nothing here invents pins, addresses or registers. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hal_glue.h"
#include "engine_time.h"
#include "state_store.h"
#include "hal_json.h"
#include "io.h"
#include "hal_clock.h"
#include "modbus_rtu.h"
#include "vsensor.h"
#include "watchdog.h"

#define SIM_SENSOR_NAME "sim1"

struct hal_glue {
	daemon_cfg_t cfg;
	io_t *io; mb_t *mb; vsensor_t *vs;
	hal_clock_t clk; bool clk_ready;
	wd_t wd; bool wd_on;
	bool pl_on; uint32_t pl_toggles, pl_errors;   /* Fix 5e: PL heartbeat */
	uint32_t wd_kicks; bool wd_disarmed; uint32_t first_ms; bool first_set;
	hal_sensor_t raw[GLUE_MAX_SENSORS]; char names[GLUE_MAX_SENSORS][24];
	int de_idx;                /* io channel index for the RS-485 DE/RE pin, -1 = none */
#ifdef GLUE_TEST_HOOKS
	bool test_fail_writes;
#endif
};

static int get1(hal_glue_t *g, const char *nm, bool *v);
static void cpy(char *d, size_t n, const char *s)   /* bounded copy, always NUL-terminated */
{
	size_t l = s ? strlen(s) : 0;
	if (!n) return;
	if (l >= n) l = n - 1;
	if (l) memmove(d, s, l);
	d[l] = 0;
}

void cfg_defaults(daemon_cfg_t *c, bool sim)
{
	memset(c, 0, sizeof *c);
	c->sim = sim;
	cpy(c->data_dir, sizeof c->data_dir, "./data"); cpy(c->log_dir, sizeof c->log_dir, "./data");
	cpy(c->http_bind, sizeof c->http_bind, "127.0.0.1"); c->http_port = 8080;
	cpy(c->io_map, sizeof c->io_map, "io_map.json");
	cpy(c->io_backend, sizeof c->io_backend, sim ? "sim" : "TODO_USER");
	cpy(c->modbus_cfg, sizeof c->modbus_cfg, sim ? "" : "TODO_USER");
	cpy(c->wd_device, sizeof c->wd_device, sim ? "" : "TODO_USER");
	c->wd_timeout_s = 0;                                  /* 0 = TODO_USER in real mode */
	c->clock_i2c_dev[0] = 0; c->clock_addr = 0x68;        /* "" = no RTC; HAL default address */
	cpy(c->fan_fmt, sizeof c->fan_fmt, "fan%d");          /* ASSUMPTION (fan1..fanN in io_map.json) */
	cpy(c->ch_pad, sizeof c->ch_pad, "pad_pump"); cpy(c->ch_heater, sizeof c->ch_heater, "heater");
	cpy(c->ch_light, sizeof c->ch_light, "light"); cpy(c->ch_sump, sizeof c->ch_sump, "sump_float");
	cpy(c->ch_heater_hw, sizeof c->ch_heater_hw, "heater_hw_ok");
	cpy(c->ch_pl_hb, sizeof c->ch_pl_hb, "pl_heartbeat");
	cpy(c->ch_buzzer, sizeof c->ch_buzzer, "buzzer"); cpy(c->ch_alarm_relay, sizeof c->ch_alarm_relay, "alarm_relay");
	cpy(c->ch_eb, sizeof c->ch_eb, "eb_contactor"); cpy(c->ch_gen, sizeof c->ch_gen, "gen_contactor"); cpy(c->ch_gen_start, sizeof c->ch_gen_start, "gen_start");
	cpy(c->ch_eb_sense, sizeof c->ch_eb_sense, "eb_sense"); cpy(c->ch_gen_sense, sizeof c->ch_gen_sense, "gen_sense");
	cpy(c->ch_feeder[0], sizeof c->ch_feeder[0], "main_feeder");
	cpy(c->ch_feeder[1], sizeof c->ch_feeder[1], "feed_line1");
	cpy(c->ch_feeder[2], sizeof c->ch_feeder[2], "feed_line2");
	cpy(c->ch_feeder[3], sizeof c->ch_feeder[3], "feed_line3");
	cpy(c->ch_feeder[4], sizeof c->ch_feeder[4], "feed_line4");
	c->sensor_max_age_s = 30; c->tz_offset_min = 330;     /* IST */
	c->csv_max_bytes = 1048576; c->csv_keep = 5;
}

/* "a.b.c" -> nested lookup in the real hal_json tree */
static const jv_t *jp(const jv_t *root, const char *dotted)
{
	char part[48]; const jv_t *v = root;
	while (v && *dotted) {
		size_t n = strcspn(dotted, "."); if (n >= sizeof part) return NULL;
		memcpy(part, dotted, n); part[n] = 0;
		v = jget(v, part);
		dotted += n; if (*dotted == '.') dotted++;
	}
	return v;
}
static void rd_s(const jv_t *h, const char *k, char *d, size_t n)
{
	const jv_t *v = jp(h, k);
	if (v && v->t == J_STR && v->str) cpy(d, n, v->str);
}
static int64_t rd_i(const jv_t *h, const char *k, int64_t def)
{
	const jv_t *v = jp(h, k);
	if (v && v->t == J_NUM) return (int64_t)v->num;
	if (v && v->t == J_BOOL) return v->b ? 1 : 0;
	return def;                                             /* absent or "TODO_*" string -> default */
}
int cfg_load(const char *path, bool sim, daemon_cfg_t *c, char *err, size_t en)
{
	jv_t *h;
	cfg_defaults(c, sim);
	if (!path) return 0;
	if (!(h = json_load(path, err, en))) return -1;
	rd_s(h, "data_dir", c->data_dir, sizeof c->data_dir); cpy(c->log_dir, sizeof c->log_dir, c->data_dir);
	rd_s(h, "log_dir", c->log_dir, sizeof c->log_dir);
	rd_s(h, "http.bind", c->http_bind, sizeof c->http_bind); c->http_port = (int)rd_i(h, "http.port", c->http_port);
	/* Fix 4: tokens. "http.token" is the old single-token key = token_cloud. "TODO_USER" / "" = unset (checked in http_set_auth). */
	rd_s(h, "http.token", c->http_auth.token_cloud, sizeof c->http_auth.token_cloud);
	rd_s(h, "http.token_cloud", c->http_auth.token_cloud, sizeof c->http_auth.token_cloud);
	rd_s(h, "http.token_hmi", c->http_auth.token_hmi, sizeof c->http_auth.token_hmi);
	rd_s(h, "http.token_eth", c->http_auth.token_eth, sizeof c->http_auth.token_eth);
	c->http_auth.trust_loopback = rd_i(h, "http.trust_loopback", 0) != 0;
	rd_s(h, "io.map", c->io_map, sizeof c->io_map);
	if (!sim) rd_s(h, "io.backend", c->io_backend, sizeof c->io_backend);
	rd_s(h, "sim.script", c->vsensor_script, sizeof c->vsensor_script);
	rd_s(h, "modbus.config", c->modbus_cfg, sizeof c->modbus_cfg);
	rd_s(h, "watchdog.device", c->wd_device, sizeof c->wd_device);
	c->wd_timeout_s = (uint32_t)rd_i(h, "watchdog.timeout_s", c->wd_timeout_s);
	rd_s(h, "clock.i2c_dev", c->clock_i2c_dev, sizeof c->clock_i2c_dev);
	c->clock_addr = (uint8_t)rd_i(h, "clock.addr", c->clock_addr);
	rd_s(h, "board.device_id", c->board_device_id, sizeof c->board_device_id); rd_s(h, "board.firmware", c->board_firmware, sizeof c->board_firmware);
	rd_s(h, "channels.fan_fmt", c->fan_fmt, sizeof c->fan_fmt); rd_s(h, "channels.pad", c->ch_pad, sizeof c->ch_pad);
	rd_s(h, "channels.heater", c->ch_heater, sizeof c->ch_heater); rd_s(h, "channels.light", c->ch_light, sizeof c->ch_light);
	rd_s(h, "channels.pl_heartbeat", c->ch_pl_hb, sizeof c->ch_pl_hb);
	rd_s(h, "channels.buzzer", c->ch_buzzer, sizeof c->ch_buzzer); rd_s(h, "channels.alarm_relay", c->ch_alarm_relay, sizeof c->ch_alarm_relay);
	rd_s(h, "channels.eb_contactor", c->ch_eb, sizeof c->ch_eb); rd_s(h, "channels.gen_contactor", c->ch_gen, sizeof c->ch_gen);
	rd_s(h, "channels.gen_start", c->ch_gen_start, sizeof c->ch_gen_start);
	rd_s(h, "channels.eb_sense", c->ch_eb_sense, sizeof c->ch_eb_sense); rd_s(h, "channels.gen_sense", c->ch_gen_sense, sizeof c->ch_gen_sense);
	rd_s(h, "channels.main_feeder", c->ch_feeder[0], sizeof c->ch_feeder[0]);
	rd_s(h, "channels.feed_line1", c->ch_feeder[1], sizeof c->ch_feeder[1]);
	rd_s(h, "channels.feed_line2", c->ch_feeder[2], sizeof c->ch_feeder[2]);
	rd_s(h, "channels.feed_line3", c->ch_feeder[3], sizeof c->ch_feeder[3]);
	rd_s(h, "channels.feed_line4", c->ch_feeder[4], sizeof c->ch_feeder[4]);
	rd_s(h, "channels.sump", c->ch_sump, sizeof c->ch_sump); rd_s(h, "channels.heater_hw", c->ch_heater_hw, sizeof c->ch_heater_hw);
	rd_s(h, "sensors.control", c->control_sensor, sizeof c->control_sensor);
	c->sensor_max_age_s = (uint32_t)rd_i(h, "sensors.max_age_s", c->sensor_max_age_s);
	c->tz_offset_min = (int)rd_i(h, "tz_offset_min", c->tz_offset_min);
	c->csv_max_bytes = (uint32_t)rd_i(h, "log.csv_max_bytes", c->csv_max_bytes);
	c->csv_keep = (uint8_t)rd_i(h, "log.csv_keep", c->csv_keep);
	c->prefer_sqlite = rd_i(h, "log.prefer_sqlite", 0) != 0;
	json_free(h);
	return 0;
}
int cfg_check_real(const daemon_cfg_t *c, char *err, size_t en)
{
	const struct { const char *k; const char *v; } t[] = {
		{ "io.backend", c->io_backend }, { "modbus.config", c->modbus_cfg }, { "watchdog.device", c->wd_device } };
	for (size_t i = 0; i < sizeof t / sizeof t[0]; i++)
		if (!t[i].v[0] || !strncmp(t[i].v, "TODO", 4)) { snprintf(err, en, "daemon.json: field '%s' is TODO_USER (blocks real mode)", t[i].k); return -1; }
	if (!strncmp(c->clock_i2c_dev, "TODO", 4)) { snprintf(err, en, "daemon.json: field 'clock.i2c_dev' is TODO_USER (blocks real mode)"); return -1; }
	if (c->wd_timeout_s == 0) { snprintf(err, en, "daemon.json: field 'watchdog.timeout_s' is TODO_USER (blocks real mode)"); return -1; }
	return 0;
}

hal_glue_t *glue_create(const daemon_cfg_t *c)
{
	hal_glue_t *g = calloc(1, sizeof *g);
	if (g) { g->cfg = *c; g->de_idx = -1; g->wd.fd = -1; }
	return g;
}

/* sim only: io_map.json may carry "init":0/1 for input channels (real io.c ignores it) */
static void sim_apply_init(hal_glue_t *g)
{
	char e[120]; jv_t *r = json_load(g->cfg.io_map, e, sizeof e); const jv_t *chs;
	if (!r) return;
	chs = jget(r, "channels");
	for (size_t i = 0; i < jlen(chs); i++) {
		const jv_t *j = jat(chs, i); int64_t v;
		if (!strcmp(cfg_str(j, "dir", "out"), "in") && cfg_i64(j, "init", &v) == CFG_OK)
			io_sim_set_input(g->io, cfg_str(j, "name", ""), v != 0);   /* ignored (-EINVAL) for non-sim channels */
	}
	json_free(r);
}
int glue_open_io(hal_glue_t *g, char *err, size_t en)
{
	bool force_sim = g->cfg.sim || !strcmp(g->cfg.io_backend, "sim");
	g->io = io_open(g->cfg.io_map, force_sim ? "sim" : NULL, err, en);   /* real mode: per-channel backend from io_map.json */
	if (!g->io) return -1;
	sim_apply_init(g);
	return 0;
}
static void fan_name(const hal_glue_t *g, int i, char *o, size_t n) { snprintf(o, n, g->cfg.fan_fmt, i + 1); }
static int need(const hal_glue_t *g, const char *nm, bool want_out, char *err, size_t en)
{
	int i = io_find(g->io, nm);
	if (i < 0) { snprintf(err, en, "missing channel '%s' in %s", nm, g->cfg.io_map); return -1; }
	if (io_is_output(g->io, i) != want_out) { snprintf(err, en, "channel '%s' in %s must be an %s", nm, g->cfg.io_map, want_out ? "output" : "input"); return -1; }
	return 0;
}
int glue_check_channels(const hal_glue_t *g, uint8_t fan_count, char *err, size_t en)
{
	char nm[32];
	if (!g->io) { snprintf(err, en, "io not open"); return -1; }
	for (int i = 0; i < fan_count; i++) { fan_name(g, i, nm, sizeof nm); if (need(g, nm, true, err, en)) return -1; }
	if (need(g, g->cfg.ch_pad, true, err, en) || need(g, g->cfg.ch_heater, true, err, en) || need(g, g->cfg.ch_light, true, err, en)) return -1;
	if (need(g, g->cfg.ch_sump, false, err, en) || need(g, g->cfg.ch_heater_hw, false, err, en)) return -1;
	/* Fix 5b: buzzer + alarm relay. In real mode a missing one is a startup error (no silent alarm). In sim they are optional. */
	if (!g->cfg.sim && (need(g, g->cfg.ch_buzzer, true, err, en) || need(g, g->cfg.ch_alarm_relay, true, err, en))) return -1;
	if (g->cfg.sim) for (int k = 0; k < 2; k++) { const char *n2 = k ? g->cfg.ch_alarm_relay : g->cfg.ch_buzzer; if (io_find(g->io, n2) >= 0 && need(g, n2, true, err, en)) return -1; }
	/* Fix 5c: power control is on only when all 5 channels exist. A partly wired set is an error (never half an ATS). */
	{
		const char *pn[5] = { g->cfg.ch_eb, g->cfg.ch_gen, g->cfg.ch_gen_start, g->cfg.ch_eb_sense, g->cfg.ch_gen_sense };
		int have = 0;
		for (int k = 0; k < 5; k++) if (io_find(g->io, pn[k]) >= 0) have++;
		if (have == 0) goto feed_check;
		if (have != 5) { snprintf(err, en, "power channels: found %d of 5 (%s, %s, %s, %s, %s) in %s: all or none", have, pn[0], pn[1], pn[2], pn[3], pn[4], g->cfg.io_map); return -1; }
		for (int k = 0; k < 3; k++) {
			if (need(g, pn[k], true, err, en)) return -1;
			/* a restart of the daemon must never open or close a contactor, so these outputs must not be forced to a safe level */
			if (!io_is_hold(g->io, io_find(g->io, pn[k]))) { snprintf(err, en, "channel '%s' in %s must have \"hold\":true (a restart must not move a contactor)", pn[k], g->cfg.io_map); return -1; }
		}
		if (need(g, pn[3], false, err, en) || need(g, pn[4], false, err, en)) return -1;
	}
feed_check:
	/* Manual feeder outputs: exactly five output channels, or none in reduced/simulation builds. */
	{
		int have = 0;
		for (int k = 0; k < 5; k++) if (io_find(g->io, g->cfg.ch_feeder[k]) >= 0) have++;
		if (have == 0) return 0;
		if (have != 5) { snprintf(err, en, "manual feeder outputs: found %d of 5 in %s; configure all five or none", have, g->cfg.io_map); return -1; }
		for (int k = 0; k < 5; k++) {
			const char *fn = g->cfg.ch_feeder[k];
			if (need(g, fn, true, err, en)) return -1;
			if (io_is_hold(g->io, io_find(g->io, fn))) { snprintf(err, en, "channel '%s' in %s must NOT have \"hold\":true (manual feeder outputs must de-energize on shutdown/failsafe)", fn, g->cfg.io_map); return -1; }
		}
	}
	return 0;
}
bool glue_feed_present(const hal_glue_t *g)
{
	if (!g->io) return false;
	for (int k = 0; k < 5; k++) if (io_find(g->io, g->cfg.ch_feeder[k]) < 0) return false;
	return true;
}
bool glue_power_present(const hal_glue_t *g)
{
	return g->io && io_find(g->io, g->cfg.ch_eb) >= 0 && io_find(g->io, g->cfg.ch_gen) >= 0 && io_find(g->io, g->cfg.ch_gen_start) >= 0 &&
	       io_find(g->io, g->cfg.ch_eb_sense) >= 0 && io_find(g->io, g->cfg.ch_gen_sense) >= 0;
}
static int get1(hal_glue_t *g, const char *nm, bool *v)
{
	int i = io_find(g->io, nm); bool x;
	if (i < 0 || io_get(g->io, i, &x) != 0) return -1;
	*v = x; return 0;
}
int glue_read_power(hal_glue_t *g, bool *grid_ok, bool *gen_ok)
{
	int bad = 0;
	if (!g->io) return -1;
	if (get1(g, g->cfg.ch_eb_sense, grid_ok)) bad = 1;
	if (get1(g, g->cfg.ch_gen_sense, gen_ok)) bad = 1;
	return bad ? -1 : 0;
}
int glue_read_contactors(hal_glue_t *g, bool *eb, bool *gen, bool *gen_start)
{
	bool a = false, b = false, c = false;
	if (!g->io || get1(g, g->cfg.ch_eb, &a) || get1(g, g->cfg.ch_gen, &b) || get1(g, g->cfg.ch_gen_start, &c)) return -1;
	*eb = a; *gen = b; *gen_start = c; return 0;
}

/* RS-485 direction pin (only when modbus config says direction "gpio") */
static void de_cb(void *ctx, bool transmit)
{
	hal_glue_t *g = ctx;
	if (g && g->io && g->de_idx >= 0 && io_set(g->io, g->de_idx, transmit) < 0) fprintf(stderr, "hal_glue: RS-485 DE/RE io_set(%d) failed\n", transmit ? 1 : 0);
}
int glue_open_modbus(hal_glue_t *g, char *err, size_t en)
{
	int rc; const char *de;
	if (g->cfg.sim) {
		g->vs = vsensor_load(g->cfg.vsensor_script, err, en);
		return g->vs ? 0 : -1;
	}
	g->mb = mb_load_config(g->cfg.modbus_cfg, false, err, en);
	if (!g->mb) return -1;
	de = mb_de_channel(g->mb);
	if (de && de[0]) {
		if (!g->io || (g->de_idx = io_find(g->io, de)) < 0 || !io_is_output(g->io, g->de_idx)) {
			snprintf(err, en, "modbus direction channel '%s' is not an output in %s", de, g->cfg.io_map);
			mb_close(g->mb); g->mb = NULL; g->de_idx = -1; return -1;
		}
	}
	rc = mb_open(g->mb, de_cb, g);
	if (rc != MB_OK) { snprintf(err, en, "modbus open failed: %s", mb_strerr(rc)); mb_close(g->mb); g->mb = NULL; return -1; }
	return 0;
}
/* fills g->raw / g->names, returns sensor count, or -1 when nothing can be polled at all */
static int poll_raw(hal_glue_t *g, uint32_t now_ms)
{
	if (!g->first_set) { g->first_ms = now_ms; g->first_set = true; }
	if (g->cfg.sim) {
		if (!g->vs) return -1;
		vsensor_get(g->vs, now_ms - g->first_ms, &g->raw[0]); cpy(g->names[0], sizeof g->names[0], SIM_SENSOR_NAME);
		return 1;
	}
	if (!g->mb) return -1;
	int n = mb_sensor_count(g->mb); if (n > GLUE_MAX_SENSORS) n = GLUE_MAX_SENSORS;
	for (int i = 0; i < n; i++) {
		mb_poll(g->mb, i, now_ms, &g->raw[i]);               /* transport errors show up as last_err / stale data -> invalid */
		cpy(g->names[i], sizeof g->names[i], mb_sensor_name(g->mb, i));
	}
	return n > 0 ? n : -1;
}
int glue_check_control_sensor(hal_glue_t *g, char *err, size_t en)
{
	int n;
	if (!g->cfg.control_sensor[0] || !strcmp(g->cfg.control_sensor, "avg")) return 0;
	n = poll_raw(g, 0); g->first_set = false;
	for (int i = 0; i < n; i++) if (!strcmp(g->names[i], g->cfg.control_sensor)) return 0;
	snprintf(err, en, "control sensor '%s' not found among configured sensors", g->cfg.control_sensor);
	return -1;
}
int glue_open_clock(hal_glue_t *g, char *err, size_t en)
{
	(void)err; (void)en;
	clock_init(&g->clk, g->cfg.clock_i2c_dev, g->cfg.clock_addr); g->clk_ready = true;
	return 0;
}
static int (*g_set_system)(int64_t) = clock_set_system;
#ifdef GLUE_TEST_HOOKS
void glue_test_set_clock_setter(int (*fn)(int64_t)) { g_set_system = fn ? fn : clock_set_system; }
#endif
int glue_sync_clock(hal_glue_t *g, int64_t utc, char *err, size_t en)
{
	int rc;
	if (g->cfg.sim && g_set_system == clock_set_system) { snprintf(err, en, "sim: the host clock is not changed"); return 1; }
	rc = g_set_system(utc);
	if (rc < 0) { snprintf(err, en, "setting the system time failed: %s", strerror(-rc)); return -1; }
	if (g->clk_ready && g->clk.i2c_dev[0]) {
		rc = rtc_write(&g->clk, utc);
		if (rc < 0) { snprintf(err, en, "system time set, but writing the RTC failed: %s", strerror(-rc)); clock_update(&g->clk); return 2; }
	}
	if (g->clk_ready) clock_update(&g->clk);
	err[0] = 0;
	return 0;
}
int glue_open_watchdog(hal_glue_t *g, char *err, size_t en)
{
	int rc;
	if (!(g->cfg.sim && !g->cfg.wd_device[0])) {          /* sim without a device: kicks are only counted */
		rc = wd_open(&g->wd, g->cfg.wd_device, (int)g->cfg.wd_timeout_s);
		if (rc < 0) { snprintf(err, en, "watchdog open failed (%s): %s", g->cfg.wd_device, strerror(-rc)); return -1; }
		g->wd_on = true;
	}
	/* Fix 5e: PL heartbeat. Optional: present only when the channel exists in io_map.json (the address is TODO_USER,
	 * never invented). Must be an output. Attached AFTER wd_open (wd_open clears the wd_t). */
	if (g->io && io_find(g->io, g->cfg.ch_pl_hb) >= 0) {
		if (need(g, g->cfg.ch_pl_hb, true, err, en)) { if (g->wd_on) { wd_close(&g->wd, false); g->wd_on = false; } return -1; }
		if (wd_pl_attach(&g->wd, g->io, g->cfg.ch_pl_hb) < 0) { snprintf(err, en, "PL heartbeat channel '%s' cannot be attached", g->cfg.ch_pl_hb); return -1; }
		g->pl_on = true;
	}
	return 0;
}
static void fill_sensors(hal_glue_t *g, int n, glue_snapshot_t *s)
{
	long st = 0, sr = 0; int nt = 0, nr = 0; bool all = !g->cfg.control_sensor[0] || !strcmp(g->cfg.control_sensor, "avg");
	for (int i = 0; i < n && i < GLUE_MAX_SENSORS; i++) {
		const hal_sensor_t *r = &g->raw[i]; glue_sensor_t *o = &s->sensors[s->n_sensors++];
		cpy(o->name, sizeof o->name, g->names[i]);
		o->valid = r->valid && r->temp_valid && r->age_s <= g->cfg.sensor_max_age_s;
		o->t10 = r->temp_dC; o->rh10 = r->rh_dPct; o->age_s = r->age_s;
		o->rh_valid = o->valid && r->rh_valid && r->rh_dPct >= 0 && r->rh_dPct <= 1000;
		if (!o->valid || (!all && strcmp(o->name, g->cfg.control_sensor))) continue;
		st += o->t10; nt++;
		if (o->rh_valid) { sr += o->rh10; nr++; }
	}
	/* rule: configured control sensor, else mean of all valid sensors (rounded to 0.1) */
	if (nt) { s->in.temp_dC = (int16_t)(st >= 0 ? (st + nt / 2) / nt : (st - nt / 2) / nt); s->in.temp_valid = true; }
	if (nr) { s->in.rh_dPct = (int16_t)((sr + nr / 2) / nr); s->in.rh_valid = true; }
}
int glue_read(hal_glue_t *g, uint32_t now_ms, int64_t batch, int32_t last_age, glue_snapshot_t *s)
{
	bool v; int n, i; int32_t a;
	memset(s, 0, sizeof *s);
	s->io_ok = true;
	if (g->clk_ready) clock_update(&g->clk);
	s->clock_ok = g->clk_ready && g->clk.clock_ok;
	s->utc = engine_utc_now();
	n = poll_raw(g, now_ms);
	if (n < 0) { s->sensor_poll_err = true; n = 0; }
	fill_sensors(g, n, s);
	a = compute_age_days(batch, s->utc, s->clock_ok, last_age, &s->age_held);
	s->age_days = a;
	s->in.age_days = a < 0 ? 0 : a > 65535 ? 65535 : (uint16_t)a;
	s->in.time_valid = s->clock_ok;
	if (s->clock_ok) {
		int64_t m = ((s->utc + (int64_t)g->cfg.tz_offset_min * 60) % 86400 + 86400) % 86400;
		s->in.minute_of_day = (uint16_t)(m / 60);
	}
	/* fail safe: unreadable float / feedback = "not ok" */
	s->in.sump_ok = false; s->in.heater_hw_ok = false;
	if (!g->io || (i = io_find(g->io, g->cfg.ch_sump)) < 0 || io_get(g->io, i, &v) != 0) s->io_ok = false; else s->in.sump_ok = v;
	if (!g->io || (i = io_find(g->io, g->cfg.ch_heater_hw)) < 0 || io_get(g->io, i, &v) != 0) s->io_ok = false; else s->in.heater_hw_ok = v;
	return s->io_ok ? 0 : -1;
}
static int put(hal_glue_t *g, const char *nm, bool on)
{
	int i = io_find(g->io, nm);
	return i < 0 ? -1 : io_set(g->io, i, on);
}
int glue_write(hal_glue_t *g, const core_outputs_t *o, uint8_t fan_count)
{
	char nm[32]; int bad = 0;
	if (!g->io) return -1;
#ifdef GLUE_TEST_HOOKS
	if (g->test_fail_writes) return -1;
#endif
	for (int i = 0; i < fan_count && i < CORE_MAX_FANS; i++) { fan_name(g, i, nm, sizeof nm); if (put(g, nm, o->fan[i])) bad = 1; }
	/* Fix 5f: fan channels ABOVE fan_count that exist in io_map.json are driven OFF every tick. A slot that is not installed is OFF
	 * (core rule), but its channel may have a failsafe level of ON (contract: F01..F08): the daemon must not leave it there. */
	for (int i = fan_count; i < CORE_MAX_FANS; i++) {
		int k; fan_name(g, i, nm, sizeof nm); k = io_find(g->io, nm);
		if (k >= 0 && io_is_output(g->io, k) && io_set(g->io, k, false)) bad = 1;
	}
	if (put(g, g->cfg.ch_pad, o->pad_pump)) bad = 1;
	if (put(g, g->cfg.ch_heater, o->heater)) bad = 1;
	if (put(g, g->cfg.ch_light, o->light)) bad = 1;
	return bad ? -1 : 0;
}
int glue_write_alarm(hal_glue_t *g, bool buzzer, bool relay)
{
	int bad = 0;
	if (!g->io) return -1;
#ifdef GLUE_TEST_HOOKS
	if (g->test_fail_writes) return -1;
#endif
	if (io_find(g->io, g->cfg.ch_buzzer) >= 0 && put(g, g->cfg.ch_buzzer, buzzer)) bad = 1;
	if (io_find(g->io, g->cfg.ch_alarm_relay) >= 0 && put(g, g->cfg.ch_alarm_relay, relay)) bad = 1;
	return bad ? -1 : 0;
}
int glue_write_power(hal_glue_t *g, bool eb, bool gen, bool gen_start)
{
	int bad = 0;
	if (!g->io) return -1;
#ifdef GLUE_TEST_HOOKS
	if (g->test_fail_writes) return -1;
#endif
	if (put(g, g->cfg.ch_eb, eb)) bad = 1;
	if (put(g, g->cfg.ch_gen, gen)) bad = 1;
	if (put(g, g->cfg.ch_gen_start, gen_start)) bad = 1;
	return bad ? -1 : 0;
}
int glue_write_feeders(hal_glue_t *g, const bool on[5])
{
	int bad = 0;
	if (!g->io || !on) return -1;
#ifdef GLUE_TEST_HOOKS
	if (g->test_fail_writes) return -1;
#endif
	for (int k = 0; k < 5; k++) if (put(g, g->cfg.ch_feeder[k], on[k])) bad = 1;
	return bad ? -1 : 0;
}
void glue_disarm_wd(hal_glue_t *g) { if (g->wd_on) { wd_close(&g->wd, true); g->wd_on = false; } g->wd_disarmed = true; }
int  glue_safe(hal_glue_t *g) { return g && g->io ? io_all_safe(g->io) : -EINVAL; }
void glue_wd_kick(hal_glue_t *g) { g->wd_kicks++; if (g->wd_on) wd_kick(&g->wd); }
void glue_pl_toggle(hal_glue_t *g)
{
	if (!g->pl_on) return;
	if (wd_pl_toggle(&g->wd) < 0) g->pl_errors++; else g->pl_toggles++;
}
bool glue_pl_present(const hal_glue_t *g) { return g->pl_on; }
uint32_t glue_pl_toggles(const hal_glue_t *g) { return g->pl_toggles; }
uint32_t glue_pl_errors(const hal_glue_t *g) { return g->pl_errors; }
uint32_t glue_wd_kicks(const hal_glue_t *g) { return g->wd_kicks; }
bool glue_wd_disarmed(const hal_glue_t *g) { return g->wd_disarmed; }
const char *glue_backend(const hal_glue_t *g) { return g->io && io_count(g->io) > 0 ? io_backend_name(g->io, 0) : "none"; }
int glue_close(hal_glue_t *g, bool disarm)
{
	if (!g) return 0;
	int safe_rc = g->io ? io_all_safe(g->io) : 0;
	if (safe_rc < 0) fprintf(stderr, "hal_glue: warning: io_all_safe failed in glue_close\n");
	if (g->wd_on) wd_close(&g->wd, disarm);
	if (disarm) g->wd_disarmed = true;
	if (g->mb) mb_close(g->mb);
	if (g->vs) vsensor_free(g->vs);
	int close_rc = g->io ? io_close(g->io) : 0;
	free(g);
	return safe_rc < 0 ? safe_rc : close_rc;
}
void *glue_io_handle(hal_glue_t *g) { return g->io; }
void glue_clock_info(const hal_glue_t *g, bool *rtc_cfg, bool *rtc_ok, int64_t *skew_s)
{
	*rtc_cfg = g->cfg.clock_i2c_dev[0] != 0;
	*rtc_ok = g->clk_ready && *rtc_cfg && g->clk.rtc_read_ok && !g->clk.rtc_osf;
	*skew_s = g->clk_ready ? g->clk.skew_s : 0;
}
void *glue_clock_handle(hal_glue_t *g) { return g->clk_ready ? &g->clk : NULL; }
#ifdef GLUE_TEST_HOOKS
void glue_test_fail_writes(hal_glue_t *g, bool fail) { g->test_fail_writes = fail; }
#endif

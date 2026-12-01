#define _POSIX_C_SOURCE 200809L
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

struct hal_glue {
	daemon_cfg_t cfg;
	io_t *io; mb_t *mb; vsensor_t *vs; hal_clock_t *clk; wd_t *wd;
	uint32_t wd_kicks; bool wd_disarmed; uint32_t first_ms; bool first_set;
	hal_sensor_t raw[GLUE_MAX_SENSORS];
};

static void cpy(char *d, size_t n, const char *s) { snprintf(d, n, "%s", s); }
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
	cpy(c->fan_fmt, sizeof c->fan_fmt, "fan%d");          /* ASSUMPTION */
	cpy(c->ch_pad, sizeof c->ch_pad, "pad_pump"); cpy(c->ch_heater, sizeof c->ch_heater, "heater");
	cpy(c->ch_light, sizeof c->ch_light, "light"); cpy(c->ch_sump, sizeof c->ch_sump, "sump_float");
	cpy(c->ch_heater_hw, sizeof c->ch_heater_hw, "heater_hw_ok");
	c->sensor_max_age_s = 30; c->tz_offset_min = 330;     /* IST */
	c->csv_max_bytes = 1048576; c->csv_keep = 5;
}
static void rd_s(const hj_t *h, const char *k, char *d, size_t n)
{
	if (hj_has(h, k)) cpy(d, n, hj_str(h, k, ""));   /* never snprintf onto itself */
}
int cfg_load(const char *path, bool sim, daemon_cfg_t *c, char *err, size_t en)
{
	hj_t *h;
	cfg_defaults(c, sim);
	if (!path) return 0;
	if (!(h = hj_open_file(path, err, en))) return -1;
	rd_s(h, "data_dir", c->data_dir, sizeof c->data_dir); cpy(c->log_dir, sizeof c->log_dir, c->data_dir);
	rd_s(h, "log_dir", c->log_dir, sizeof c->log_dir);
	rd_s(h, "http.bind", c->http_bind, sizeof c->http_bind); c->http_port = (int)hj_int(h, "http.port", c->http_port);
	rd_s(h, "io.map", c->io_map, sizeof c->io_map);
	if (!sim) rd_s(h, "io.backend", c->io_backend, sizeof c->io_backend);
	rd_s(h, "sim.script", c->vsensor_script, sizeof c->vsensor_script);
	rd_s(h, "modbus.config", c->modbus_cfg, sizeof c->modbus_cfg);
	rd_s(h, "watchdog.device", c->wd_device, sizeof c->wd_device);
	c->wd_timeout_s = (uint32_t)hj_int(h, "watchdog.timeout_s", c->wd_timeout_s);
	rd_s(h, "channels.fan_fmt", c->fan_fmt, sizeof c->fan_fmt); rd_s(h, "channels.pad", c->ch_pad, sizeof c->ch_pad);
	rd_s(h, "channels.heater", c->ch_heater, sizeof c->ch_heater); rd_s(h, "channels.light", c->ch_light, sizeof c->ch_light);
	rd_s(h, "channels.sump", c->ch_sump, sizeof c->ch_sump); rd_s(h, "channels.heater_hw", c->ch_heater_hw, sizeof c->ch_heater_hw);
	rd_s(h, "sensors.control", c->control_sensor, sizeof c->control_sensor);
	c->sensor_max_age_s = (uint32_t)hj_int(h, "sensors.max_age_s", c->sensor_max_age_s);
	c->tz_offset_min = (int)hj_int(h, "tz_offset_min", c->tz_offset_min);
	c->csv_max_bytes = (uint32_t)hj_int(h, "log.csv_max_bytes", c->csv_max_bytes);
	c->csv_keep = (uint8_t)hj_int(h, "log.csv_keep", c->csv_keep);
	c->prefer_sqlite = hj_int(h, "log.prefer_sqlite", 0) != 0;
	hj_close(h);
	return 0;
}
int cfg_check_real(const daemon_cfg_t *c, char *err, size_t en)
{
	const struct { const char *k; const char *v; } t[] = {
		{ "io.backend", c->io_backend }, { "modbus.config", c->modbus_cfg }, { "watchdog.device", c->wd_device } };
	for (size_t i = 0; i < sizeof t / sizeof t[0]; i++)
		if (!strcmp(t[i].v, "TODO_USER") || !t[i].v[0]) { snprintf(err, en, "daemon.json: field '%s' is TODO_USER (blocks real mode)", t[i].k); return -1; }
	if (c->wd_timeout_s == 0) { snprintf(err, en, "daemon.json: field 'watchdog.timeout_s' is TODO_USER (blocks real mode)"); return -1; }
	return 0;
}

hal_glue_t *glue_create(const daemon_cfg_t *c)
{
	hal_glue_t *g = calloc(1, sizeof *g);
	if (g) g->cfg = *c;
	return g;
}
int glue_open_io(hal_glue_t *g, char *err, size_t en)
{
	g->io = io_open(g->cfg.io_map, g->cfg.sim ? "sim" : g->cfg.io_backend, err, en);
	return g->io ? 0 : -1;
}
static void fan_name(const hal_glue_t *g, int i, char *o, size_t n) { snprintf(o, n, g->cfg.fan_fmt, i + 1); }
int glue_check_channels(const hal_glue_t *g, uint8_t fan_count, char *err, size_t en)
{
	char nm[32]; const char *req[5];
	if (!g->io) { snprintf(err, en, "io not open"); return -1; }
	for (int i = 0; i < fan_count; i++) {
		fan_name(g, i, nm, sizeof nm);
		if (!io_has_channel(g->io, nm)) { snprintf(err, en, "missing channel '%s' in %s", nm, g->cfg.io_map); return -1; }
	}
	req[0] = g->cfg.ch_pad; req[1] = g->cfg.ch_heater; req[2] = g->cfg.ch_light; req[3] = g->cfg.ch_sump; req[4] = g->cfg.ch_heater_hw;
	for (int i = 0; i < 5; i++)
		if (!io_has_channel(g->io, req[i])) { snprintf(err, en, "missing channel '%s' in %s", req[i], g->cfg.io_map); return -1; }
	return 0;
}
int glue_open_modbus(hal_glue_t *g, char *err, size_t en)
{
	if (g->cfg.sim) {
		g->vs = vsensor_open(g->cfg.vsensor_script, err, en);
		return g->vs ? 0 : -1;
	}
	g->mb = mb_load_config(g->cfg.modbus_cfg, false, err, en);
	return g->mb ? 0 : -1;
}
static int poll_raw(hal_glue_t *g, uint32_t now_ms)
{
	if (!g->first_set) { g->first_ms = now_ms; g->first_set = true; }
	if (g->cfg.sim) return g->vs ? vsensor_poll(g->vs, (now_ms - g->first_ms) / 1000u, g->raw, GLUE_MAX_SENSORS) : -1;
	return g->mb ? mb_poll(g->mb, g->raw, GLUE_MAX_SENSORS) : -1;
}
int glue_check_control_sensor(hal_glue_t *g, char *err, size_t en)
{
	int n;
	if (!g->cfg.control_sensor[0] || !strcmp(g->cfg.control_sensor, "avg")) return 0;
	n = poll_raw(g, 0); g->first_set = false;
	for (int i = 0; i < n; i++) if (!strcmp(g->raw[i].name, g->cfg.control_sensor)) return 0;
	snprintf(err, en, "control sensor '%s' not found among polled sensors", g->cfg.control_sensor);
	return -1;
}
int glue_open_clock(hal_glue_t *g, char *err, size_t en) { g->clk = clock_open(err, en); return g->clk ? 0 : -1; }
int glue_open_watchdog(hal_glue_t *g, char *err, size_t en)
{
	if (g->cfg.sim && !g->cfg.wd_device[0]) return 0;      /* sim: no device, kicks only counted */
	g->wd = wd_open(g->cfg.wd_device, g->cfg.wd_timeout_s, err, en);
	return g->wd ? 0 : -1;
}
static int16_t to_d10(double v)
{
	double x = v * 10.0 + (v < 0 ? -0.5 : 0.5);
	return x > 32767.0 ? 32767 : x < -32768.0 ? -32768 : (int16_t)x;
}
static void fill_sensors(hal_glue_t *g, int n, glue_snapshot_t *s)
{
	long st = 0, sr = 0; int nt = 0, nr = 0; bool all = !g->cfg.control_sensor[0] || !strcmp(g->cfg.control_sensor, "avg");
	for (int i = 0; i < n && i < GLUE_MAX_SENSORS; i++) {
		const hal_sensor_t *r = &g->raw[i]; glue_sensor_t *o = &s->sensors[s->n_sensors++];
		cpy(o->name, sizeof o->name, r->name);
		o->valid = r->valid && r->age_s <= g->cfg.sensor_max_age_s;
		o->t10 = to_d10(r->temp_c); o->rh10 = to_d10(r->rh_pct); o->age_s = r->age_s;
		o->rh_valid = o->valid && r->rh_pct >= 0.0 && r->rh_pct <= 100.0;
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
	bool v; int n; int32_t a;
	memset(s, 0, sizeof *s);
	s->io_ok = true;
	if (g->clk) clock_update(g->clk);
	s->clock_ok = g->clk && clock_ok(g->clk);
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
	if (!g->io || io_read(g->io, g->cfg.ch_sump, &v) != 0) s->io_ok = false; else s->in.sump_ok = v;
	if (!g->io || io_read(g->io, g->cfg.ch_heater_hw, &v) != 0) s->io_ok = false; else s->in.heater_hw_ok = v;
	return s->io_ok ? 0 : -1;
}
int glue_write(hal_glue_t *g, const core_outputs_t *o, uint8_t fan_count)
{
	char nm[32]; int bad = 0;
	if (!g->io) return -1;
	for (int i = 0; i < fan_count && i < CORE_MAX_FANS; i++) { fan_name(g, i, nm, sizeof nm); if (io_write(g->io, nm, o->fan[i])) bad = 1; }
	if (io_write(g->io, g->cfg.ch_pad, o->pad_pump)) bad = 1;
	if (io_write(g->io, g->cfg.ch_heater, o->heater)) bad = 1;
	if (io_write(g->io, g->cfg.ch_light, o->light)) bad = 1;
	return bad ? -1 : 0;
}
void glue_disarm_wd(hal_glue_t *g) { if (g->wd) { wd_close(g->wd, true); g->wd = NULL; } g->wd_disarmed = true; }
void glue_safe(hal_glue_t *g) { if (g->io) io_all_safe(g->io); }
void glue_wd_kick(hal_glue_t *g) { g->wd_kicks++; if (g->wd) wd_kick(g->wd); }
uint32_t glue_wd_kicks(const hal_glue_t *g) { return g->wd_kicks; }
bool glue_wd_disarmed(const hal_glue_t *g) { return g->wd_disarmed; }
const char *glue_backend(const hal_glue_t *g) { return g->io ? io_backend(g->io) : "none"; }
void glue_close(hal_glue_t *g, bool disarm)
{
	if (!g) return;
	if (g->io) { io_all_safe(g->io); io_close(g->io); }
	if (g->wd) wd_close(g->wd, disarm);
	if (disarm) g->wd_disarmed = true;
	if (g->mb) mb_close(g->mb);
	if (g->vs) vsensor_close(g->vs);
	if (g->clk) clock_close(g->clk);
	free(g);
}
void *glue_io_handle(hal_glue_t *g) { return g->io; }
void *glue_clock_handle(hal_glue_t *g) { return g->clk; }

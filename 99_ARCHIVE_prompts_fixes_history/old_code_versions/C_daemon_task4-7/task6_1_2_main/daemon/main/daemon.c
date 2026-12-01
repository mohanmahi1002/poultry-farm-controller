#define _POSIX_C_SOURCE 200809L
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "daemon.h"
#include "engine_time.h"
#include "json_out.h"
#include "logstore.h"

static uint32_t real_mono_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
}
uint32_t (*daemon_mono_ms)(void) = real_mono_ms;
volatile sig_atomic_t daemon_sig_term, daemon_sig_hup, daemon_sig_usr1;

struct daemon {
	daemon_cfg_t cfg;
	app_settings_t set; persist_state_t st, saved;
	core_state_t cs; cmdq_t q; hal_glue_t *g;
	daemon_status_t stat;
	bool started, shut, save_failed, first_tick;
	uint32_t start_ms, last_ms, next_deadline_ms, last_save_ms, last_sample_ms;
	uint64_t uptime_ms;
	uint32_t alarms_prev, acked, mask_prev;
	run_mode_t mode_prev;
	int64_t last_hk_utc;
};

static void ev(uint8_t lvl, const char *code, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#include <stdarg.h>
static void ev(uint8_t lvl, const char *code, const char *fmt, ...)
{
	char t[120]; va_list a;
	va_start(a, fmt); vsnprintf(t, sizeof t, fmt, a); va_end(a);
	log_event(lvl, code, t);
}
static void apply_settings(daemon_t *d, const app_settings_t *s)
{
	d->set = *s;
	cmdq_set_limits(&d->q, s->manual_default_s, s->manual_max_s, s->core.fan_count);
}

/* ---------- startup ---------- */
daemon_t *daemon_create(const daemon_cfg_t *cfg, char *err, size_t en)
{
	daemon_t *d = calloc(1, sizeof *d);
	logstore_cfg_t lc; settings_report_t rep; char e2[120]; int sr;
	if (!d) { snprintf(err, en, "out of memory"); return NULL; }
	d->cfg = *cfg;
	lc = (logstore_cfg_t){ cfg->log_dir, cfg->prefer_sqlite, 90, cfg->csv_max_bytes, cfg->csv_keep };
	if (logstore_open(&lc) != 0) { snprintf(err, en, "cannot open log in %s", cfg->log_dir); goto fail; }
	memset(&rep, 0, sizeof rep);
	settings_load(cfg->data_dir, &d->set, &rep);
	if (rep.origin != SET_SRC_FILE) ev(1, "SETTINGS_FALLBACK", "settings loaded from %s", rep.origin == SET_SRC_BAK ? "backup" : "defaults");
	if (core_settings_validate(&d->set.core) != CORE_OK) ev(3, "SETTINGS_INVALID", "loaded settings invalid: core runs fail-safe");
	sr = state_load(cfg->data_dir, &d->st);
	if (sr) ev(1, "STATE_FALLBACK", "state loaded from %s", sr == 1 ? "backup" : "defaults");
	if (!d->st.clean_shutdown) ev(1, "UNCLEAN_BOOT", "previous run did not shut down cleanly");
	d->st.boot_count++; d->st.clean_shutdown = false;
	cmdq_init(&d->q, d->set.manual_default_s, d->set.manual_max_s, d->set.core.fan_count);
	cmdq_import(&d->q, &d->st, engine_utc_now());
	core_state_init(&d->cs);
	if (!(d->g = glue_create(cfg))) { snprintf(err, en, "out of memory"); goto fail; }
	if (glue_open_io(d->g, err, en)) goto fail;
	if (glue_check_channels(d->g, d->set.core.fan_count, err, en)) goto fail;
	if (glue_open_modbus(d->g, err, en)) goto fail;
	if (glue_check_control_sensor(d->g, err, en)) goto fail;
	if (glue_open_clock(d->g, err, en)) goto fail;
	if (glue_open_watchdog(d->g, err, en)) goto fail;
	(void)e2;
	state_save(cfg->data_dir, &d->st);
	d->saved = d->st; d->first_tick = true;
	ev(0, "BOOT", "poultryd %s started (%s), boot #%u", DAEMON_VERSION, cfg->sim ? "sim" : "real", d->st.boot_count);
	return d;
fail:
	if (d->g) glue_close(d->g, false);
	logstore_close();
	free(d);
	return NULL;
}

/* ---------- tick ---------- */
static bool st_differs(const persist_state_t *a, const persist_state_t *b)
{
	if (a->mode != b->mode || a->mode_source != b->mode_source || a->mode_expiry_utc != b->mode_expiry_utc || a->n_ov != b->n_ov) return true;
	for (int i = 0; i < a->n_ov; i++)
		if (a->ov[i].out != b->ov[i].out || a->ov[i].index != b->ov[i].index || a->ov[i].on != b->ov[i].on ||
		    a->ov[i].source != b->ov[i].source || a->ov[i].expiry_utc != b->ov[i].expiry_utc) return true;
	return a->batch_start_utc != b->batch_start_utc || a->last_age_days != b->last_age_days || a->revision != b->revision ||
	       a->boot_count != b->boot_count || a->clean_shutdown != b->clean_shutdown || a->lead_fan != b->lead_fan;
}
static void persist(daemon_t *d, uint32_t now_ms, bool clean)
{
	persist_state_t p = d->st;
	cmdq_export(&d->q, &p);
	p.revision = d->set.revision; p.lead_fan = d->cs.rot; p.clean_shutdown = clean;
	if (!clean && !st_differs(&p, &d->saved) && (uint32_t)(now_ms - d->last_save_ms) < 60000u) return;
	d->st = p;
	if (state_save(d->cfg.data_dir, &p) == 0) { d->saved = p; d->last_save_ms = now_ms; d->save_failed = false; }
	else if (!d->save_failed) { d->save_failed = true; ev(3, "STATE_SAVE_FAIL", "cannot save state"); }
}
static void alarm_events(daemon_t *d, uint32_t now_alarms)
{
	uint32_t ch = now_alarms ^ d->alarms_prev;
	for (unsigned b = 0; b < 32 && ch; b++)
		if (ch & (1u << b)) {
			bool on = (now_alarms >> b) & 1u;
			ev(on ? 2 : 0, on ? "ALARM_ON" : "ALARM_OFF", "%s", alarm_name(b));
		}
	d->alarms_prev = now_alarms;
}
static uint32_t out_mask(const core_outputs_t *o, uint8_t n)
{
	uint32_t m = 0;
	for (unsigned i = 0; i < n && i < CORE_MAX_FANS; i++) if (o->fan[i]) m |= 1u << i;
	return m | (o->pad_pump ? 1u << 8 : 0) | (o->heater ? 1u << 9 : 0) | (o->light ? 1u << 10 : 0);
}
static void fill_status(daemon_t *d, const glue_snapshot_t *sn, const core_outputs_t *o, const cmdq_mask_t *m, int nm, bool failsafe, bool healthy)
{
	daemon_status_t *s = &d->stat;
	s->mode = d->q.mode; s->mode_source = d->q.mode_source; s->mode_expiry_utc = d->q.mode_expiry_utc; s->n_overrides = d->q.n_ov;
	memcpy(s->fan, o->fan, sizeof s->fan); s->fan_count = d->set.core.fan_count;
	s->pad = o->pad_pump; s->heater = o->heater; s->light = o->light;
	s->phase = o->phase; s->eff_target_dC = o->eff_target_dC; s->failsafe_settings = failsafe;
	s->alarms = o->alarms; s->alarms_unacked = o->alarms & ~d->acked;
	memcpy(s->sensors, sn->sensors, sizeof s->sensors); s->n_sensors = sn->n_sensors;
	s->temp_valid = sn->in.temp_valid; s->temp_dC = sn->in.temp_dC; s->rh_valid = sn->in.rh_valid; s->rh_dPct = sn->in.rh_dPct;
	s->age_days = sn->age_days; s->age_held = sn->age_held; s->clock_ok = sn->clock_ok; s->utc = sn->utc;
	memcpy(s->masks, m, sizeof(cmdq_mask_t) * (size_t)nm); s->n_masks = (uint8_t)nm;
	s->revision = d->set.revision; s->boot_count = d->st.boot_count; s->log_write_errors = logstore_write_errors();
	snprintf(s->io_backend, sizeof s->io_backend, "%s", glue_backend(d->g));
	snprintf(s->log_backend, sizeof s->log_backend, "%s", logstore_backend_name());
	s->uptime_s = (uint32_t)(d->uptime_ms / 1000u); s->late_ticks = d->stat.late_ticks;
	s->healthy = healthy; s->wd_kicks = glue_wd_kicks(d->g);
}
static void mask_events(daemon_t *d, const cmdq_mask_t *m, int nm)
{
	uint32_t sig = 0;
	for (int i = 0; i < nm; i++) sig |= 1u << (m[i].out == OUT_FAN ? m[i].index : 8 + (unsigned)m[i].out);
	if (sig != d->mask_prev && sig) ev(1, "MANUAL_MASKED", "manual command masked by safety: %s", m[0].reason);
	d->mask_prev = sig;
}
static void sample(daemon_t *d, uint32_t now_ms, const glue_snapshot_t *sn, const core_outputs_t *o)
{
	log_sample_t ls;
	if (!d->first_tick && (uint32_t)(now_ms - d->last_sample_ms) < d->set.sample_interval_s * 1000u) return;
	d->last_sample_ms = now_ms;
	ls.utc = sn->utc; ls.temp_c10 = sn->in.temp_valid ? sn->in.temp_dC : INT16_MIN;   /* INT16_MIN = invalid */
	ls.rh10 = sn->in.rh_valid ? sn->in.rh_dPct : INT16_MIN;
	ls.outputs_mask = out_mask(o, d->set.core.fan_count); ls.alarms_mask = o->alarms; ls.mode = d->q.mode;
	logstore_sample(&ls);
}
static void tick(daemon_t *d, uint32_t now_ms)
{
	glue_snapshot_t sn; core_outputs_t out; cmdq_mask_t m[CMDQ_MAX_MASKS]; cmdq_safety_t sf; int nm = 0, rc;
	bool healthy = true, failsafe = false, wrote = false;
	if (glue_read(d->g, now_ms, d->st.batch_start_utc, d->st.last_age_days, &sn) < 0) healthy = false;
	d->st.last_age_days = sn.age_days;
	cmdq_apply(&d->q, sn.utc); cmdq_expire(&d->q, sn.utc);
	if (cmdq_take_ack(&d->q)) d->acked = d->alarms_prev;
	memset(&out, 0, sizeof out);
	rc = core_tick(&d->set.core, &sn.in, &d->cs, &out, now_ms);
	if (rc == CORE_OK) {
		sf.crit_heat = out.phase == CORE_PHASE_CRITICAL; sf.sump_low = !sn.in.sump_ok; sf.heater_fault = !sn.in.heater_hw_ok;
		nm = cmdq_resolve(&d->q, &out, &sf, m, CMDQ_MAX_MASKS);
		wrote = true;
	} else if (rc == CORE_ERR_SETTINGS) { failsafe = true; out.alarms |= CORE_ALM_BAD_SETTINGS; wrote = true; }
	else healthy = false;
	if (!wrote || glue_write(d->g, &out, d->set.core.fan_count) < 0) { healthy = false; glue_safe(d->g); }
	d->acked &= out.alarms;
	alarm_events(d, out.alarms); mask_events(d, m, nm);
	if (d->q.mode != d->mode_prev) { ev(0, "MODE", "mode now %s", d->q.mode == MODE_MANUAL ? "MANUAL" : "AUTO"); d->mode_prev = d->q.mode; }
	persist(d, now_ms, false);
	sample(d, now_ms, &sn, &out);
	if (sn.utc - d->last_hk_utc >= 3600) { logstore_housekeeping(sn.utc); d->last_hk_utc = sn.utc; }
	d->stat.ticks++;
	if (!healthy) d->stat.unhealthy_ticks++;
	fill_status(d, &sn, &out, m, nm, failsafe, healthy);
	if (healthy) glue_wd_kick(d->g);
	d->first_tick = false;
}
int daemon_step(daemon_t *d, uint32_t now_ms)
{
	uint32_t lag;
	if (!d->started) { d->started = true; d->start_ms = d->last_ms = d->next_deadline_ms = now_ms; }
	if ((int32_t)(now_ms - d->next_deadline_ms) < 0) return 0;
	d->uptime_ms += (uint32_t)(now_ms - d->last_ms); d->last_ms = now_ms;
	lag = now_ms - d->next_deadline_ms;
	d->stat.loop_lag_ms = lag;
	if (lag > d->stat.loop_lag_max_ms) d->stat.loop_lag_max_ms = lag;
	if (lag > DAEMON_LATE_MS) {
		d->stat.late_ticks++;
		ev(1, "TICK_LATE", "tick late by %u ms", (unsigned)lag);
		d->next_deadline_ms = now_ms + 1000u;          /* no catch-up burst */
	} else d->next_deadline_ms += 1000u;
	tick(d, now_ms);
	return 1;
}

/* ---------- settings / signals / loop ---------- */
int daemon_reload_settings(daemon_t *d)
{
	app_settings_t n; settings_report_t rep; char e[96];
	memset(&rep, 0, sizeof rep);
	settings_load(d->cfg.data_dir, &n, &rep);
	if (rep.origin != SET_SRC_FILE) { ev(1, "SETTINGS_RELOAD_FAIL", "settings file invalid, kept previous settings"); return -1; }
	if (core_settings_validate(&n.core) != CORE_OK) { ev(1, "SETTINGS_RELOAD_FAIL", "settings fail validation, kept previous"); return -1; }
	if (glue_check_channels(d->g, n.core.fan_count, e, sizeof e)) { ev(1, "SETTINGS_RELOAD_FAIL", "%s", e); return -1; }
	apply_settings(d, &n);
	ev(0, "SETTINGS_RELOADED", "settings reloaded, revision %u", n.revision);
	return 0;
}
void daemon_dump_status(daemon_t *d)
{
	char b[1536];
	if (status_to_json(&d->stat, b, sizeof b) < 0) ev(1, "STATUS_DUMP", "status too large to dump");
	else log_event(0, "STATUS_DUMP", b);   /* truncated to the event text size by the store */
}
int daemon_poll_signals(daemon_t *d)
{
	if (daemon_sig_term) return 1;
	if (daemon_sig_hup) { daemon_sig_hup = 0; daemon_reload_settings(d); }
	if (daemon_sig_usr1) { daemon_sig_usr1 = 0; daemon_dump_status(d); }
	return 0;
}
int daemon_run(daemon_t *d, http_server_t *h)
{
	for (;;) {
		struct pollfd p; int32_t wait = 0; uint32_t now;
		if (daemon_poll_signals(d)) return 0;
		now = daemon_mono_ms();
		if (d->started) { wait = (int32_t)(d->next_deadline_ms - now); wait = wait < 0 ? 0 : wait > 1000 ? 1000 : wait; }
		p.fd = h ? http_fd(h) : -1; p.events = POLLIN; p.revents = 0;
		if (poll(&p, 1, (int)wait) > 0 && h && (p.revents & POLLIN)) http_service(h);
		daemon_step(d, daemon_mono_ms());
	}
}
void daemon_shutdown(daemon_t *d)
{
	if (d->shut) return;
	d->shut = true;
	persist(d, daemon_mono_ms(), true);
	glue_safe(d->g);
	glue_disarm_wd(d->g);
	ev(0, "SHUTDOWN", "clean shutdown");
	logstore_close();
}
void daemon_destroy(daemon_t *d)
{
	if (!d) return;
	glue_close(d->g, false);
	free(d);
}
const daemon_status_t *daemon_status(const daemon_t *d) { return &d->stat; }
hal_glue_t *daemon_glue(daemon_t *d) { return d->g; }

/* ---------- API ---------- */
int daemon_status_json(daemon_t *d, char *buf, size_t n) { return status_to_json(&d->stat, buf, n); }
int daemon_settings_json(daemon_t *d, char *buf, size_t n) { return settings_to_json(&d->set, buf, n); }
int daemon_events_json(daemon_t *d, uint64_t since, int max, char *buf, size_t n)
{
	daemon_event_t e[64]; jw_t w; int c; uint64_t last = since;
	(void)d;
	if (max < 1) max = 1;
	if (max > 64) max = 64;
	c = log_events_since(since, max, e);
	if (c < 0) c = 0;
	jw_init(&w, buf, n); jw_obj_begin(&w, NULL); jw_arr_begin(&w, "events");
	for (int i = 0; i < c; i++) {
		jw_obj_begin(&w, NULL); jw_uint(&w, "seq", e[i].seq); jw_int(&w, "utc", e[i].utc); jw_uint(&w, "level", e[i].level);
		jw_str(&w, "code", e[i].code); jw_str(&w, "text", e[i].text); jw_obj_end(&w);
		last = e[i].seq;
	}
	jw_arr_end(&w); jw_uint(&w, "next_seq", last); jw_bool(&w, "more", c == max && last < logstore_last_seq());
	jw_obj_end(&w);
	return jw_finish(&w);
}
int daemon_health_json(daemon_t *d, char *buf, size_t n)
{
	jw_t w; const daemon_status_t *s = &d->stat;
	jw_init(&w, buf, n); jw_obj_begin(&w, NULL);
	jw_str(&w, "version", DAEMON_VERSION); jw_bool(&w, "ok", s->healthy); jw_uint(&w, "uptime_s", s->uptime_s);
	jw_uint(&w, "loop_lag_ms", s->loop_lag_ms); jw_uint(&w, "loop_lag_max_ms", s->loop_lag_max_ms);
	jw_uint(&w, "late_ticks", s->late_ticks); jw_uint(&w, "ticks", s->ticks); jw_uint(&w, "unhealthy_ticks", s->unhealthy_ticks);
	jw_uint(&w, "watchdog_kicks", s->wd_kicks); jw_uint(&w, "log_write_errors", logstore_write_errors());
	jw_obj_end(&w);
	return jw_finish(&w);
}
static void add_note(char *err, size_t en, const char *tag, const char *list)
{
	size_t l;
	if (!err || !en || !list[0]) return;
	l = strlen(err);
	snprintf(err + l, en - l, "%s%s: %s", l ? "; " : "", tag, list);
}
int daemon_put_settings(daemon_t *d, const char *json, size_t len, cmd_source_t src, char *err, size_t en)
{
	app_settings_t n; settings_report_t rep; char e[96];
	if (!d || !json || !err || !en) return DAEMON_ERR_BADARG;
	err[0] = 0; memset(&rep, 0, sizeof rep);
	if (settings_parse(json, len, &n, &rep) < 0) { snprintf(err, en, "rejected: %s", rep.err); return DAEMON_ERR_SETTINGS; }
	if (core_settings_validate(&n.core) != CORE_OK) { snprintf(err, en, "rejected: settings failed core validation"); return DAEMON_ERR_SETTINGS; }
	if (glue_check_channels(d->g, n.core.fan_count, e, sizeof e)) { snprintf(err, en, "rejected: %s", e); return DAEMON_ERR_SETTINGS; }
	n.revision = d->set.revision + 1;
	if (settings_save(d->cfg.data_dir, &n) < 0) { snprintf(err, en, "rejected: cannot save settings"); return DAEMON_ERR_SETTINGS; }
	apply_settings(d, &n);
	add_note(err, en, "clamped", rep.clamped); add_note(err, en, "unknown", rep.unknown);
	ev(0, "SETTINGS_PUT", "settings revision %u from source %d", n.revision, (int)src);
	return DAEMON_OK;
}
int daemon_submit_command(daemon_t *d, const daemon_cmd_t *c, char *err, size_t en)
{
	if (!d || !c) return DAEMON_ERR_BADARG;
	return cmdq_submit(&d->q, c, engine_utc_now(), err, en);
}

/* ---------- selftest ---------- */
int daemon_selftest(const daemon_cfg_t *cfg, FILE *out)
{
	app_settings_t s; settings_report_t rep; hal_glue_t *g; char e[160]; int bad = 0;
	memset(&rep, 0, sizeof rep);
	settings_load(cfg->data_dir, &s, &rep);
	fprintf(out, "config: data_dir=%s mode=%s\n", cfg->data_dir, cfg->sim ? "sim" : "real");
	if (core_settings_validate(&s.core) != CORE_OK) { fprintf(out, "FAIL settings invalid\n"); bad = 1; } else fprintf(out, "ok   settings\n");
	if (!(g = glue_create(cfg))) { fprintf(out, "FAIL out of memory\n"); return 1; }
	if (glue_open_io(g, e, sizeof e)) { fprintf(out, "FAIL io: %s\n", e); bad = 1; }
	else if (glue_check_channels(g, s.core.fan_count, e, sizeof e)) { fprintf(out, "FAIL channels: %s\n", e); bad = 1; }
	else fprintf(out, "ok   channels (%u fans + pad, heater, light, sump, heater_hw)\n", s.core.fan_count);
	if (glue_open_modbus(g, e, sizeof e)) { fprintf(out, "FAIL sensors: %s\n", e); bad = 1; }
	else if (glue_check_control_sensor(g, e, sizeof e)) { fprintf(out, "FAIL sensors: %s\n", e); bad = 1; }
	else fprintf(out, "ok   sensors\n");
	glue_close(g, false);
	fprintf(out, bad ? "SELFTEST FAIL\n" : "SELFTEST PASS\n");
	return bad;
}

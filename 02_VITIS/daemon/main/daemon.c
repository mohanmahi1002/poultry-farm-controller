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
#include "atomic_file.h"
#include "alarm_wire.h"
#include "power_wire.h"

#define EVENTS_MAX_PAGE 200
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
	bool started, shut, save_failed, safe_fail_logged, first_tick;
	uint32_t start_ms, last_ms, next_deadline_ms, last_save_ms, last_sample_ms;
	uint64_t uptime_ms;
	uint32_t mask_prev; alarm_wire_t aw;
	bool stat_mem_read; bool des_fan[CORE_MAX_FANS];   /* Fix 5g-6: what the core wanted, before overrides and safety masks */
	int64_t alarm_since[AW_CHANNELS];                 /* Fix 5g-5: UTC of the last RAISED event per alarm (state alarms[].since) */
	power_wire_t pw; bool pw_synced;                 /* Fix 5c */
	bool feeders_enabled; bool feeder_on[5];         /* five dashboard-controlled outputs; boot default OFF */
	run_mode_t mode_prev;
	int64_t last_hk_utc;
	uint32_t log_epoch; uint64_t epoch_seen_seq;   /* Fix 4: events feed epoch, see load_epoch() */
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

/* Fix 4: `epoch` of the events feed (shared contract C: changes only if the log is wiped). The logstore has no epoch of its
 * own, so the engine keeps <data_dir>/log_epoch = "<epoch> <last seq seen>". If the log's last seq is now LOWER than the one
 * seen before, the log was wiped or replaced: epoch + 1. Saved at boot, hourly and at shutdown. Missing file = epoch 1. */
static void save_epoch(daemon_t *d)
{
	char b[48]; int n = snprintf(b, sizeof b, "%u %llu\n", d->log_epoch, (unsigned long long)logstore_last_seq());
	if (n > 0 && af_write(d->cfg.data_dir, "log_epoch", b, (size_t)n, NULL, NULL) == 0) d->epoch_seen_seq = logstore_last_seq();
}
static void load_epoch(daemon_t *d)
{
	char b[48]; size_t n = 0; unsigned ep = 1; unsigned long long seen = 0;
	char path[AF_PATH];
	snprintf(path, sizeof path, "%s/log_epoch", d->cfg.data_dir);
	if (af_read(path, b, sizeof b, &n) >= 0 && sscanf(b, "%u %llu", &ep, &seen) < 1) { ep = 1; seen = 0; }
	if (ep == 0) ep = 1;
	if (logstore_last_seq() < seen) { ep++; ev(2, "LOG_EPOCH", "log was wiped or replaced: epoch is now %u", ep); }
	d->log_epoch = ep;
	save_epoch(d);
}
/* Event code -> contract kind (telemetry | alarm | power | feed | config | command | boot | health). Samples are not events. */
static const char *event_kind(const char *code)
{
	static const struct { const char *pre; const char *kind; } t[] = {
		{ "BOOT", "boot" }, { "SHUTDOWN", "boot" }, { "UNCLEAN_BOOT", "boot" },
		{ "ALARM_", "alarm" }, { "POWER", "power" }, { "FEED", "feed" },
		{ "SETTINGS", "config" }, { "CMD", "command" }, { "MODE", "command" }, { "MANUAL", "command" } };
	for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) if (!strncmp(code, t[i].pre, strlen(t[i].pre))) return t[i].kind;
	return "health";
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
	load_epoch(d);
	sr = state_load(cfg->data_dir, &d->st);
	if (sr) ev(1, "STATE_FALLBACK", "state loaded from %s", sr == 1 ? "backup" : "defaults");
	if (!d->st.clean_shutdown) ev(1, "UNCLEAN_BOOT", "previous run did not shut down cleanly");
	d->st.boot_count++; d->st.clean_shutdown = false;
	cmdq_init(&d->q, d->set.manual_default_s, d->set.manual_max_s, d->set.core.fan_count);
	cmdq_import(&d->q, &d->st, engine_utc_now());
	core_state_init(&d->cs);
	aw_init(&d->aw);
	core_set_lead_fan(&d->cs, d->st.lead_fan);          /* Fix 5a: the saved lead fan was never given back after a reboot */
	if (!(d->g = glue_create(cfg))) { snprintf(err, en, "out of memory"); goto fail; }
	if (glue_open_io(d->g, err, en)) goto fail;
	if (glue_check_channels(d->g, d->set.core.fan_count, err, en)) goto fail;
	pw_init(&d->pw, glue_power_present(d->g));
	d->feeders_enabled = glue_feed_present(d->g);
	if (glue_open_modbus(d->g, err, en)) goto fail;
	if (glue_check_control_sensor(d->g, err, en)) goto fail;
	if (glue_open_clock(d->g, err, en)) goto fail;
	if (glue_open_watchdog(d->g, err, en)) goto fail;
	(void)e2;
	if (d->set.flock_start_date[0]) {
		int64_t flock_utc=0;
		if (settings_flock_date_to_utc(d->set.flock_start_date, cfg->tz_offset_min, &flock_utc)==0 && flock_utc>0) d->st.batch_start_utc=flock_utc;
	}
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
	p.revision = d->set.revision; p.lead_fan = core_get_lead_fan(&d->cs); p.clean_shutdown = clean;
	if (!clean && !st_differs(&p, &d->saved) && (uint32_t)(now_ms - d->last_save_ms) < 60000u) return;
	d->st = p;
	if (state_save(d->cfg.data_dir, &p) == 0) { d->saved = p; d->last_save_ms = now_ms; d->save_failed = false; }
	else if (!d->save_failed) { d->save_failed = true; ev(3, "STATE_SAVE_FAIL", "cannot save state"); }
}
/* Fix 5b: events come from the alarm module (one RAISED per activation, ACKED, CLEARED), not from raw flag changes. */
static void alarm_events(daemon_t *d, int64_t utc)
{
	const alarm_out_t *a = &d->aw.out;
	for (unsigned i = 0; i < a->n_events; i++) {
		const alarm_event_t *e = &a->ev[i];
		const char *nm = alarm_name(e->channel);
		if (e->type == ALARM_EV_RAISED) { ev(e->level == LEVEL_CRITICAL ? 2 : 1, "ALARM_ON", "%s", nm); if (e->channel < AW_CHANNELS) d->alarm_since[e->channel] = utc; }
		else if (e->type == ALARM_EV_ACKED) ev(0, "ALARM_ACK", "%s", nm);
		else if (e->type == ALARM_EV_CLEARED) ev(0, "ALARM_OFF", "%s", nm);
	}
	if (a->events_dropped) ev(1, "ALARM_EVENTS_LOST", "alarm module dropped events in one tick");
}
/* Fix 5c: events from the power wiring: POWER_STATE per ATS state change, POWER_FAULT, POWER_INTERLOCK, POWER_GEN_START / _STOP. */
static void power_events(daemon_t *d, ats_state_t from)
{
	power_wire_t *p = &d->pw;
	if (!p->enabled) return;
	if (p->changed) {
		ev(p->out.state == ATS_FAULT || p->out.state == ATS_GEN_LOCKOUT ? 3 : 1, "POWER_STATE", "%s -> %s", pw_state_name(from), pw_state_name(p->out.state));
		if (p->out.state == ATS_FAULT) ev(3, "POWER_FAULT", "%s", pw_fault_name(p->out.fault));
	}
	if (p->out.interlock_trip) ev(3, "POWER_INTERLOCK", "EB and GEN were both requested: both refused");
	if (p->out.gen_start != p->prev_gen_start) { ev(1, p->out.gen_start ? "POWER_GEN_START" : "POWER_GEN_STOP", "generator run request %s", p->out.gen_start ? "ON" : "OFF"); p->prev_gen_start = p->out.gen_start; }
}
/* Manual feeder state changes are logged individually; there is no feeder automation or sensor state. */
static void feeder_event(unsigned i, bool on)
{
	static const char *const names[5] = { "Main feeder", "Feeder line 1", "Feeder line 2", "Feeder line 3", "Feeder line 4" };
	ev(0, "FEEDER_MANUAL", "%s manually switched %s", names[i], on ? "ON" : "OFF");
}
static uint32_t out_mask(const daemon_t *d, const core_outputs_t *o, uint8_t n)
{
	uint32_t m = 0;
	for (unsigned i = 0; i < n && i < CORE_MAX_FANS; i++) if (o->fan[i]) m |= 1u << i;
	/* bits 0-15 = F01..F16; pad/heater/light on bits 18/19/20 as in the shared contract (section B). They sat on bits 8-10
	 * before Fix 2, which collide with fans 9-11 now that there are 16 fans. Log rows written earlier use the old layout. */
	m |= (o->pad_pump ? 1u << 18 : 0) | (o->heater ? 1u << 19 : 0) | (o->light ? 1u << 20 : 0);
	/* Fix 5c: the other contract-B output bits: 16 ALARM_RELAY, 17 BUZZER, 23 GEN_START, 25 EB_CONTACTOR, 26 GEN_CONTACTOR */
	if (d->aw.out.relay) m |= 1u << 16;
	if (d->aw.out.buzzer) m |= 1u << 17;
	if (d->pw.enabled) m |= (d->pw.out.gen_start ? 1u << 23 : 0) | (d->pw.out.eb_close ? 1u << 25 : 0) | (d->pw.out.gen_close ? 1u << 26 : 0);
	/* Manual feeder outputs: bits 21,22,27,28,29. */
	{ static const uint8_t bits[5] = {21,22,27,28,29}; if (d->feeders_enabled) for (unsigned i=0;i<5;i++) if (d->feeder_on[i]) m |= 1u << bits[i]; }
	return m;
}
/* Fix 5g-5: MemAvailable of /proc/meminfo in kB. false = not readable (not Linux): the state then says null, nothing is guessed. */
static bool read_mem_avail_kb(uint32_t *kb)
{
	FILE *f = fopen("/proc/meminfo", "r"); char ln[96]; unsigned long v; bool ok = false;
	if (!f) return false;
	while (fgets(ln, sizeof ln, f)) if (sscanf(ln, "MemAvailable: %lu kB", &v) == 1) { *kb = (uint32_t)v; ok = true; break; }
	fclose(f);
	return ok;
}
/* Fix 5g-6: seconds until a CYCLE fan next changes state, or -1 when that cannot be said. It repeats the arithmetic of cyc_eval()
 * in core.c (every fan starts ON, staggered by its rank among the installed CYCLE fans); a test checks it against real ticks.
 * Only for installed CYCLE + AUTO fans in phase NORMAL without the hot override. TEMP fans change with the temperature: -1. */
static int32_t cycle_next_change_s(const daemon_t *d, unsigned slot, uint32_t now_ms)
{
	const core_cycle_t *c = &d->cs.cyc;
	unsigned rank = 0;
	if (d->stat.phase != CORE_PHASE_NORMAL || d->cs.hot || !c->set || c->on == 0 || c->off == 0) return -1;
	for (unsigned j = 0; j < slot; j++) {
		bool inst = true, temp = d->set.core.fan_mode == CORE_FAN_TEMP;
		if (d->set.core.use_fan_cfg) { inst = d->set.core.fan_cfg[j].installed; temp = d->set.core.fan_cfg[j].role == CORE_FAN_TEMP; }
		if (inst && !temp) rank++;
	}
	uint32_t e = now_ms - c->t0, dly = (uint32_t)rank * c->stag, left;
	if (e < dly) left = dly - e;
	else { uint32_t pos = (e - dly) % (c->on + c->off); left = pos < c->on ? c->on - pos : c->on + c->off - pos; }
	return (int32_t)((left + 999u) / 1000u);
}
/* Fix 5g-6: why the pad pump is on or off, a short id. Derived from the core state of the last tick. */
static void pad_reason(const daemon_t *d, const cmdq_mask_t *m, int nm, bool on, char *out, size_t n)
{
	const char *r;
	const core_state_t *c = &d->cs;
	bool manual = d->q.mode == MODE_MANUAL, ovr = false;
	for (int i = 0; i < d->q.n_ov; i++) if (d->q.ov[i].out == OUT_PAD) ovr = manual;
	for (int i = 0; i < nm; i++) if (m[i].out == OUT_PAD) { snprintf(out, n, "%s", m[i].reason); return; }   /* safety mask: sump_low */
	if (ovr) r = on ? "manual_on" : "manual_off";
	else if (!d->set.core.pad_enable) r = "disabled";
	else if (on) r = c->pulse_run ? "pulse_on" : c->pad_hot ? "hot" : c->pad_dry ? "dry" : "on";
	else if (!(c->pad_hot || c->pad_dry)) r = "no_demand";
	else if (c->phase == CORE_PHASE_SENSOR_LOST) r = "sensor_lost";
	else if (!c->sump_db) r = "sump_low";
	else if (!c->air_ok || (uint32_t)(d->last_ms - c->air_since) < d->set.core.pad_airflow_delay_ms) r = "waiting_for_airflow";
	else r = c->pulse_run ? "pulse_off" : "no_demand";
	snprintf(out, n, "%s", r);
}
static void fill_status(daemon_t *d, const glue_snapshot_t *sn, const core_outputs_t *o, const cmdq_mask_t *m, int nm, bool failsafe, bool healthy)
{
	daemon_status_t *s = &d->stat;
	s->mode = d->q.mode; s->mode_source = d->q.mode_source; s->mode_expiry_utc = d->q.mode_expiry_utc; s->n_overrides = d->q.n_ov;
	memcpy(s->fan, o->fan, sizeof s->fan); s->fan_count = d->set.core.fan_count;
	s->pad = o->pad_pump; s->heater = o->heater; s->light = o->light;
	s->phase = o->phase; s->eff_target_dC = o->eff_target_dC; s->failsafe_settings = failsafe;
	s->alarms = o->alarms; s->alarms_unacked = d->aw.out.unacked_mask & o->alarms;
	s->buzzer = d->aw.out.buzzer; s->alarm_relay = d->aw.out.relay; s->buzzer_muted = d->aw.out.muted;
	memcpy(s->sensors, sn->sensors, sizeof s->sensors); s->n_sensors = sn->n_sensors;
	s->temp_valid = sn->in.temp_valid; s->temp_dC = sn->in.temp_dC; s->rh_valid = sn->in.rh_valid; s->rh_dPct = sn->in.rh_dPct;
	s->age_days = sn->age_days; s->age_held = sn->age_held; s->clock_ok = sn->clock_ok; s->utc = sn->utc;
	memcpy(s->masks, m, sizeof(cmdq_mask_t) * (size_t)nm); s->n_masks = (uint8_t)nm;
	s->revision = d->set.revision; s->boot_count = d->st.boot_count; s->log_write_errors = logstore_write_errors();
	snprintf(s->io_backend, sizeof s->io_backend, "%s", glue_backend(d->g));
	snprintf(s->log_backend, sizeof s->log_backend, "%s", logstore_backend_name());
	s->uptime_s = (uint32_t)(d->uptime_ms / 1000u); s->late_ticks = d->stat.late_ticks;
	s->healthy = healthy; s->wd_kicks = glue_wd_kicks(d->g);
	s->pl_enabled = glue_pl_present(d->g); s->pl_toggles = glue_pl_toggles(d->g); s->pl_errors = glue_pl_errors(d->g);
	s->pw_enabled = d->pw.enabled;
	s->fd_enabled = d->feeders_enabled;
	memcpy(s->feeder_on, d->feeder_on, sizeof s->feeder_on);
	/* Fix 5g-5: contract D alarms[], clock{}, board{} */
	s->n_al = 0;
	for (unsigned i = 0; i < AW_CHANNELS; i++) {
		alarm_phase_t ph = d->aw.st.ch[i].phase;
		if (ph != ALARM_PH_ACTIVE && ph != ALARM_PH_RTN) continue;
		s->al[s->n_al].bit = (uint8_t)i; s->al[s->n_al].crit = aw_level_critical(i); s->al[s->n_al].returned = ph == ALARM_PH_RTN;
		s->al[s->n_al].acked = ph == ALARM_PH_ACTIVE && d->aw.st.ch[i].acked; s->al[s->n_al].since = d->alarm_since[i] ? d->alarm_since[i] : sn->utc; s->n_al++;
	}
	{ bool rc, ro; int64_t sk; glue_clock_info(d->g, &rc, &ro, &sk); s->clock_rtc = rc; s->clock_rtc_ok = ro; s->clock_offset_s = sk; }
	snprintf(s->daemon_version, sizeof s->daemon_version, "%s", DAEMON_VERSION);
	snprintf(s->board_device_id, sizeof s->board_device_id, "%s", d->cfg.board_device_id); snprintf(s->board_firmware, sizeof s->board_firmware, "%s", d->cfg.board_firmware);
	if (d->stat.ticks % 10 == 0 || !d->stat_mem_read) { s->free_mem_valid = read_mem_avail_kb(&s->free_mem_kb); d->stat_mem_read = true; }   /* /proc/meminfo, every 10 s is enough */
	/* Fix 5g-6 */
	s->stage = d->cs.stage; s->cmd_src_set = d->q.last_src_set; s->cmd_src = (uint8_t)d->q.last_src;
	for (unsigned i = 0; i < CORE_MAX_FANS; i++) {
		bool inst = false, temp = d->set.core.fan_mode == CORE_FAN_TEMP; uint8_t ctl = 0; bool ovr = false;
		if (i < d->set.core.fan_count) {
			inst = true;
			if (d->set.core.use_fan_cfg) { inst = d->set.core.fan_cfg[i].installed; temp = d->set.core.fan_cfg[i].role == CORE_FAN_TEMP; ctl = (uint8_t)d->set.core.fan_cfg[i].ctl; }
		}
		s->fx[i].installed = inst; s->fx[i].role_temp = temp; s->fx[i].manual_until = 0;
		if (d->q.mode == MODE_MANUAL)
			for (int k = 0; k < d->q.n_ov; k++)
				if (d->q.ov[k].out == OUT_FAN && d->q.ov[k].index == i) { ctl = d->q.ov[k].on ? 1 : 2; s->fx[i].manual_until = d->q.ov[k].expiry_utc; ovr = true; }
		s->fx[i].ctl = ctl; s->fx[i].desired = inst && d->des_fan[i]; s->fx[i].commanded = o->fan[i];
		s->fx[i].next_change_s = (inst && !temp && ctl == 0 && !ovr && s->fx[i].desired == s->fx[i].commanded) ? cycle_next_change_s(d, i, d->last_ms) : -1;
	}
	pad_reason(d, m, nm, o->pad_pump, s->pad_reason, sizeof s->pad_reason);
	s->light_manual = false;
	if (d->q.mode == MODE_MANUAL) for (int k = 0; k < d->q.n_ov; k++) if (d->q.ov[k].out == OUT_LIGHT) s->light_manual = true;
	s->buzzer_muted_until = 0;
	if (d->aw.out.muted && d->aw.cfg.mute_timeout_ms) {
		uint32_t used = d->last_ms - d->aw.st.mute_since;
		s->buzzer_muted_until = sn->utc + (used >= d->aw.cfg.mute_timeout_ms ? 0 : (d->aw.cfg.mute_timeout_ms - used) / 1000u);
	}
	s->sensor_age_s = -1;
	if (sn->in.temp_valid) for (unsigned i = 0; i < sn->n_sensors; i++) if (strcmp(sn->sensors[i].name, d->cfg.control_sensor) == 0 && sn->sensors[i].valid) s->sensor_age_s = (int32_t)sn->sensors[i].age_s;
	if (d->pw.enabled) {
		const power_wire_t *p = &d->pw;
		s->pw_grid_ok = p->grid_ok; s->pw_gen_ok = p->gen_ok; s->pw_eb = p->out.eb_close; s->pw_gen = p->out.gen_close; s->pw_gen_start = p->out.gen_start;
		s->pw_state = p->out.state; s->pw_fault = p->out.fault; s->pw_gate = p->gate; s->pw_load_mask = p->out.load_mask;
		snprintf(s->pw_source, sizeof s->pw_source, "%s", pw_source_name(p)); s->pw_last_transfer_utc = p->last_transfer_utc;
		s->pw_gen_test_left_s = pw_manual_left_s(p, d->last_ms);
	}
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
	ls.outputs_mask = out_mask(d, o, d->set.core.fan_count); ls.alarms_mask = o->alarms; ls.mode = d->q.mode;
	logstore_sample(&ls);
}
/* Fix 5g-2: set the clock. Time-based state (manual override expiry, flock age, light program) follows the new time from the next tick;
 * everything that measures durations (alarms, power, feed, restart gates) uses the monotonic clock and does not jump. */
static void do_sync_clock(daemon_t *d, int64_t want, uint32_t tag, int64_t before)
{
	char e[120] = ""; int rc = glue_sync_clock(d->g, want, e, sizeof e);
	if (rc == 0) ev(1, "CLOCK_SYNC", "system time set from %lld to %lld (change %lld s)", (long long)before, (long long)want, (long long)(want - before));
	else if (rc == 2) ev(1, "CLOCK_SYNC", "system time set from %lld to %lld (change %lld s); %s", (long long)before, (long long)want, (long long)(want - before), e);
	else if (rc == 1) { ev(1, "CLOCK_SYNC_SIM", "requested %lld, not applied: %s", (long long)want, e); cmdq_fail_tag(&d->q, tag, before); }
	else { ev(2, "CLOCK_SYNC_FAIL", "requested %lld: %s", (long long)want, e); cmdq_fail_tag(&d->q, tag, before); }
}
static void tick(daemon_t *d, uint32_t now_ms)
{
	glue_snapshot_t sn; core_outputs_t out; cmdq_mask_t m[CMDQ_MAX_MASKS]; cmdq_safety_t sf; int nm = 0, rc;
	bool healthy = true, failsafe = false, wrote = false, mute; cmdq_ack_t ar; bool have_ack; uint16_t amask = 0; uint32_t mute_min = 0, sync_tag = 0; int64_t sync_utc = 0; cmdq_feeders_t fcmd; bool have_feeders; ats_state_t pw_from; cmdq_power_t pc; bool have_pwr;
	if (glue_read(d->g, now_ms, d->st.batch_start_utc, d->st.last_age_days, &sn) < 0) healthy = false;
	/* Contract-E safe temperature envelope: an out-of-range control reading is treated as a lost sensor,
	 * forcing the core's configured sensor-loss fan pattern and alarm instead of feeding bad data to curves. */
	if (sn.in.temp_valid && (sn.in.temp_dC < d->set.safe_min_dC || sn.in.temp_dC > d->set.safe_max_dC)) {
		sn.in.temp_valid=false; sn.in.rh_valid=false;
	}
	d->st.last_age_days = sn.age_days;
	cmdq_apply(&d->q, sn.utc); cmdq_expire(&d->q, sn.utc);
	memset(&ar, 0, sizeof ar); have_ack = cmdq_take_ack_req(&d->q, &ar); mute = cmdq_take_mute(&d->q, &mute_min);
	if (cmdq_take_sync(&d->q, &sync_utc, &sync_tag)) do_sync_clock(d, sync_utc, sync_tag, sn.utc);
	memset(&fcmd, 0, sizeof fcmd); have_feeders = cmdq_take_feeders(&d->q, &fcmd);
	memset(&pc, 0, sizeof pc); have_pwr = cmdq_take_power(&d->q, &pc);
	/* Fix 5c: the ATS runs on its own, before and independent of the core (a core error must not stop a transfer). A failed input read
	 * keeps the last good value and makes the tick unhealthy. First tick: read the held contactor outputs back, never assume GRID. */
	pw_from = d->pw.prev_state;
	if (d->pw.enabled) {
		if (glue_read_power(d->g, &d->pw.grid_ok, &d->pw.gen_ok) < 0) healthy = false;
		if (!d->pw_synced) {
			bool eb = false, gen = false, gs = false; int k;
			if (glue_read_contactors(d->g, &eb, &gen, &gs) < 0) { healthy = false; eb = gen = gs = false; }
			k = pw_boot_sync(&d->pw, now_ms, d->pw.grid_ok, d->pw.gen_ok, eb, gen, gs); d->pw_synced = true;
			if (k == 3) ev(3, "POWER_FAULT", "%s", pw_fault_name(d->pw.st.fault));
			if (k) ev(k == 3 ? 3 : 1, "POWER_BOOT_SYNC", "%s", k == 1 ? "EB contactor was closed: resumed on grid" : k == 2 ? "GEN contactor was closed: resumed on generator" : "BOTH contactors were closed: opening both, FAULT");
			pw_from = d->pw.prev_state;
		}
		if (have_pwr) {                                    /* Fix 5g-4: operator requests to the ATS, after the boot sync, before the ATS tick */
			if (pc.reset) {
				if (pw_request_reset(&d->pw)) { ev(1, "POWER_REQUEST_REFUSED", "reset_power refused: %s", d->pw.why); cmdq_fail_tag(&d->q, pc.reset_tag, sn.utc); }
				else ev(1, "POWER_RESET_CMD", "operator reset of the ATS (was %s)", pw_state_name(d->pw.st.state));
			}
			if (pc.start) {
				if (pw_request_start(&d->pw, now_ms, pc.dur_s)) { ev(1, "POWER_REQUEST_REFUSED", "gen_start refused: %s", d->pw.why); cmdq_fail_tag(&d->q, pc.start_tag, sn.utc); }
				else ev(1, "POWER_GEN_TEST", "operator generator test run for %u s (no transfer)", (unsigned)pc.dur_s);
			}
		}
		pw_tick(&d->pw, now_ms, sn.utc, false);
	}
	/* Manual feeders: no sensor reads, automatic sequencing, schedules, timers or temperature/power interlocks. */
	if (have_feeders && d->feeders_enabled) {
		for (unsigned i = 0; i < 5; i++) if (fcmd.pending[i]) {
			d->feeder_on[i] = fcmd.on[i];
			feeder_event(i, fcmd.on[i]);
		}
	}
	memset(&out, 0, sizeof out);
	rc = core_tick(&d->set.core, &sn.in, &d->cs, &out, now_ms);
	if (rc == CORE_OK) {
		sf.crit_heat = out.phase == CORE_PHASE_CRITICAL; sf.sump_low = !sn.in.sump_ok; sf.heater_fault = !sn.in.heater_hw_ok;
		memcpy(d->des_fan, out.fan, sizeof d->des_fan);
		nm = cmdq_resolve(&d->q, &out, &sf, m, CMDQ_MAX_MASKS);
		wrote = true;
	} else if (rc == CORE_ERR_SETTINGS) { failsafe = true; out.alarms |= CORE_ALM_BAD_SETTINGS; wrote = true; }
	else healthy = false;
	if (wrote) pw_gate(&d->pw, &out, d->set.core.fan_count);   /* staggered restart after a source change (Fix 5c) */
	if (!wrote || glue_write(d->g, &out, d->set.core.fan_count) < 0) { healthy = false; if (glue_safe(d->g) < 0) { d->stat.safe_write_errors++; if (!d->safe_fail_logged) { ev(3, "SAFE_WRITE_FAIL", "failed driving outputs to safe level"); d->safe_fail_logged = true; } } memset(d->feeder_on, 0, sizeof d->feeder_on); }
	else if (d->feeders_enabled && glue_write_feeders(d->g, d->feeder_on) < 0) { healthy = false; if (glue_safe(d->g) < 0) { d->stat.safe_write_errors++; if (!d->safe_fail_logged) { ev(3, "SAFE_WRITE_FAIL", "failed driving outputs to safe level"); d->safe_fail_logged = true; } } memset(d->feeder_on, 0, sizeof d->feeder_on); }
	else d->safe_fail_logged = false;
	if (d->pw.enabled && glue_write_power(d->g, d->pw.out.eb_close, d->pw.out.gen_close, d->pw.out.gen_start) < 0) healthy = false;
	out.alarms |= pw_alarm_bits(&d->pw);
	power_events(d, pw_from);
	if (mute) d->aw.cfg.mute_timeout_ms = mute_min * 60000u;   /* Fix 5g-1: 0 = until the next new alarm */
	for (unsigned i = 0; have_ack && i < ar.n; i++) {   /* Fix 5g-5: single-alarm acks. One that cannot be acked is refused, never kept waiting */
		unsigned b = ar.r[i].bit; alarm_phase_t ph = b < AW_CHANNELS ? d->aw.st.ch[b].phase : ALARM_PH_IDLE;
		if (b < AW_CHANNELS && ((ph == ALARM_PH_ACTIVE && !d->aw.st.ch[b].acked) || ph == ALARM_PH_RTN)) amask |= (uint16_t)(1u << b);
		else { ev(1, "ALARM_ACK_REFUSED", "%s: %s", alarm_name(b), ph == ALARM_PH_ACTIVE ? "already acknowledged" : "not active"); cmdq_fail_tag(&d->q, ar.r[i].tag, sn.utc); }
	}
	aw_tick(&d->aw, now_ms, out.alarms, have_ack && ar.all, mute, amask);
	if (glue_write_alarm(d->g, d->aw.out.buzzer, d->aw.out.relay) < 0) healthy = false;
	alarm_events(d, sn.utc); mask_events(d, m, nm);
	if (d->q.mode != d->mode_prev) { ev(0, "MODE", "mode now %s", d->q.mode == MODE_MANUAL ? "MANUAL" : "AUTO"); d->mode_prev = d->q.mode; }
	persist(d, now_ms, false);
	sample(d, now_ms, &sn, &out);
	if (sn.utc - d->last_hk_utc >= 3600) { logstore_housekeeping(sn.utc); d->last_hk_utc = sn.utc; save_epoch(d); }
	d->stat.ticks++;
	if (!healthy) d->stat.unhealthy_ticks++;
	fill_status(d, &sn, &out, m, nm, failsafe, healthy);
	if (healthy) { glue_wd_kick(d->g); glue_pl_toggle(d->g); }   /* Fix 5e: heartbeat only on a healthy tick, never otherwise */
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
	char b[2048];   /* Fix 5c: the status JSON grew (power block) */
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
		/* Fix 4: poll() only watches the LISTENING socket, so a connection that was accepted but whose bytes arrive later would
		 * never be read (it was dropped after 5 s). The HTTP server is built to be polled every ~10 ms: wake that often and
		 * always call http_service() (non-blocking, < 30 ms; with no client it is one failed accept()). */
		if (h && wait > DAEMON_HTTP_POLL_MS) wait = DAEMON_HTTP_POLL_MS;
		(void)poll(&p, 1, (int)wait);
		if (h) http_service(h);
		daemon_step(d, daemon_mono_ms());
	}
}
void daemon_shutdown(daemon_t *d)
{
	if (d->shut) return;
	d->shut = true;
	persist(d, daemon_mono_ms(), true);
	if (glue_safe(d->g) < 0) { d->stat.safe_write_errors++; ev(3, "SHUTDOWN_SAFE_FAIL", "failed driving outputs safe on shutdown"); }
	glue_disarm_wd(d->g);
	ev(0, "SHUTDOWN", "clean shutdown");
	save_epoch(d);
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
	/* Shared contract C: {ok,epoch,oldest_seq,last_seq,events:[{seq,ts,kind,...}]}. Fix 4 adds ok/epoch/oldest_seq/last_seq and
	 * per event ts/kind; the older keys (utc, level, code, text, next_seq, more) stay. Cap 200 (was 64). */
	daemon_event_t e[EVENTS_MAX_PAGE], first; jw_t w; int c; uint64_t last = since, oldest = 0;
	if (max < 1) max = 1;
	if (max > EVENTS_MAX_PAGE) max = EVENTS_MAX_PAGE;
	c = log_events_since(since, max, e);
	if (c < 0) c = 0;
	if (log_events_since(0, 1, &first) == 1) oldest = first.seq;
	jw_init(&w, buf, n); jw_obj_begin(&w, NULL); jw_bool(&w, "ok", true); jw_uint(&w, "epoch", d ? d->log_epoch : 1);
	jw_uint(&w, "oldest_seq", oldest); jw_uint(&w, "last_seq", logstore_last_seq());
	jw_arr_begin(&w, "events");
	for (int i = 0; i < c; i++) {
		jw_obj_begin(&w, NULL); jw_uint(&w, "seq", e[i].seq); jw_int(&w, "ts", e[i].utc); jw_str(&w, "kind", event_kind(e[i].code));
		jw_int(&w, "utc", e[i].utc); jw_uint(&w, "level", e[i].level);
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
	/* Fix 4: the keys of shared contract C that were missing */
	jw_uint(&w, "tick_age_ms", d->started ? (uint32_t)(daemon_mono_ms() - d->last_ms) : 0u); jw_uint(&w, "boot_count", d->st.boot_count);
	jw_bool(&w, "clock_ok", s->clock_ok); jw_uint(&w, "settings_version", d->set.revision);
	jw_uint(&w, "loop_lag_ms", s->loop_lag_ms); jw_uint(&w, "loop_lag_max_ms", s->loop_lag_max_ms);
	jw_uint(&w, "late_ticks", s->late_ticks); jw_uint(&w, "ticks", s->ticks); jw_uint(&w, "unhealthy_ticks", s->unhealthy_ticks);
	jw_uint(&w, "watchdog_kicks", s->wd_kicks); jw_bool(&w, "pl_heartbeat", s->pl_enabled); jw_uint(&w, "pl_heartbeat_toggles", s->pl_toggles); jw_uint(&w, "pl_heartbeat_errors", s->pl_errors); jw_uint(&w, "log_write_errors", logstore_write_errors()); jw_uint(&w, "safe_write_errors", s->safe_write_errors);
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
	app_settings_t n; settings_report_t rep; char e[96]; int pr;
	char translated[16384]; const char *apply_json = json; size_t apply_len = len;
	if (!d || !json || !err || !en) return DAEMON_ERR_BADARG;
	err[0] = 0; memset(&rep, 0, sizeof rep);
	/* Website contract-E is a nested document; convert only documented, unit-safe
	 * fields to native schema v2. Unsupported contract fields fail loudly. */
	if (strstr(json, "\"cycle\"") || strstr(json, "\"temp\"") ||
	    strstr(json, "\"humidity\"") || strstr(json, "\"pad\"") ||
	    strstr(json, "\"heater\"") ||
	    strstr(json, "\"power\"") || strstr(json, "\"limits\"") ||
	    strstr(json, "\"manual\"") ||
	    strstr(json, "\"flock_start_date\"") || strstr(json, "\"clock_policy\"") ||
	    strstr(json, "\"feed\"")) {
		int tn = settings_contract_e_to_native(json, len, translated, sizeof translated, err, en);
		if (tn < 0) return DAEMON_ERR_SETTINGS;
		apply_json = translated; apply_len = (size_t)tn;
	}
	/* Fix 3: merge into the CURRENT settings, base_version required (a partial PUT can no longer reset other fields) */
	pr = settings_put(&d->set, apply_json, apply_len, &n, &rep);
	if (pr == SET_PUT_STALE) { snprintf(err, en, "stale: %s", rep.err); return DAEMON_ERR_STALE; }
	if (pr < 0) { snprintf(err, en, "rejected: %s", rep.err); return DAEMON_ERR_SETTINGS; }
	if (core_settings_validate(&n.core) != CORE_OK) { snprintf(err, en, "rejected: settings failed core validation"); return DAEMON_ERR_SETTINGS; }
	if (glue_check_channels(d->g, n.core.fan_count, e, sizeof e)) { snprintf(err, en, "rejected: %s", e); return DAEMON_ERR_SETTINGS; }
	n.revision = d->set.revision + 1;
	if (settings_save(d->cfg.data_dir, &n) < 0) { snprintf(err, en, "rejected: cannot save settings"); return DAEMON_ERR_SETTINGS; }
	if (strcmp(n.flock_start_date,d->set.flock_start_date)!=0) {
		int64_t old_batch=d->st.batch_start_utc, flock_utc=0;
		if (n.flock_start_date[0] && settings_flock_date_to_utc(n.flock_start_date,d->cfg.tz_offset_min,&flock_utc)<0) {
			(void)settings_save(d->cfg.data_dir,&d->set); snprintf(err,en,"rejected: invalid flock_start_date"); return DAEMON_ERR_SETTINGS;
		}
		d->st.batch_start_utc=flock_utc; d->st.last_age_days=0;
		if (state_save(d->cfg.data_dir,&d->st)<0) { d->st.batch_start_utc=old_batch; (void)settings_save(d->cfg.data_dir,&d->set); snprintf(err,en,"rejected: could not persist flock start date"); return DAEMON_ERR_SETTINGS; }
	}
	apply_settings(d, &n);
	add_note(err, en, "clamped", rep.clamped); add_note(err, en, "unknown", rep.unknown);
	ev(0, "SETTINGS_PUT", "settings revision %u from source %d", n.revision, (int)src);
	return DAEMON_OK;
}
int daemon_submit_command(daemon_t *d, const daemon_cmd_t *c, char *err, size_t en)
{
	if (!d || !c) return DAEMON_ERR_BADARG;
	if ((c->type == CMD_GEN_START || c->type == CMD_POWER_RESET) && !d->pw.enabled) {
		snprintf(err, en, "power control is not installed (io_map.json has no ATS channels)");
		return DAEMON_ERR_BADARG;
	}
	if (c->type == CMD_SET_FEEDER && !d->feeders_enabled) {
		snprintf(err, en, "manual feeder outputs are not installed (io_map.json must define all five feeder outputs)");
		return DAEMON_ERR_BADARG;
	}
	return cmdq_submit(&d->q, c, engine_utc_now(), err, en);
}

int daemon_command_result(daemon_t *d, uint32_t tag, int64_t *applied_utc)
{
	if (!d) return DAEMON_CMD_UNKNOWN;
	return cmdq_result(&d->q, tag, applied_utc);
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

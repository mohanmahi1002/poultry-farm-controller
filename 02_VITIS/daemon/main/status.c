#include <stdio.h>
#include <string.h>
#include "hal_clock.h"
#include "status.h"
#include "json_out.h"
static const char *const alarm_names[] = { "critical_heat", "sensor_lost", "fan_fail_suspect", "sump_low", "heater_hw_fault", "bad_settings",
	"gen_start_fail", "ats_fault", "grid_fail", "feed_fail", "feed_sensor" };
const char *alarm_name(unsigned bit) { return bit < sizeof alarm_names / sizeof alarm_names[0] ? alarm_names[bit] : "unknown"; }
/* Fix 5g-5: plain-language text of each alarm for the website / HMI (index = alarm bit) */
static const char *const alarm_texts[] = {
	"Critical heat: shed temperature at or above the critical limit", "Temperature sensor lost: fixed fallback ventilation is running",
	"Fan failure suspected: temperature is not following the fans", "Water sump low: pad pump is blocked",
	"Heater hardware fault", "Settings invalid: fail-safe ventilation is running",
	"Generator did not start: no backup power", "ATS fault: both contactors are held open or interlocked",
	"Grid power lost", "Feed system failed: motors stopped", "Feed sensor fault: hopper / end-pan sensor" };
int alarm_bit_from_name(const char *name)
{
	if (!name) return -1;
	for (unsigned i = 0; i < sizeof alarm_names / sizeof alarm_names[0]; i++) if (strcmp(name, alarm_names[i]) == 0) return (int)i;
	return -1;
}
static const char *const phase_names[] = { "NORMAL", "CRITICAL", "FALLBACK" };   /* Fix 5g-6: contract D values (core SENSOR_LOST = FALLBACK); were lower case */
static const char *const src_names[] = { "LOCAL_AUTO", "ONLINE_WEB", "UART_HMI", "ETH_CTRL" };
static void alarm_list(jw_t *w, const char *key, uint32_t m)
{
	jw_arr_begin(w, key);
	for (unsigned b = 0; b < 32; b++) if (m & (1u << b)) jw_str(w, NULL, alarm_name(b));
	jw_arr_end(w);
}
static void out_name(const cmdq_mask_t *m, char *o, size_t n)
{
	if (m->out == OUT_FAN) snprintf(o, n, "fan%u", m->index + 1u);
	else snprintf(o, n, "%s", m->out == OUT_PAD ? "pad" : m->out == OUT_HEATER ? "heater" : "light");
}
int status_to_json(const daemon_status_t *s, char *buf, size_t n)
{
	jw_t w; char nm[16];
	jw_init(&w, buf, n); jw_obj_begin(&w, NULL);
	jw_str(&w, "mode", s->mode == MODE_MANUAL ? "manual" : "auto");
	jw_str(&w, "mode_source", src_names[s->mode_source & 3]);
	jw_int(&w, "mode_expires_utc", s->mode_expiry_utc); jw_uint(&w, "overrides", s->n_overrides);
	/* Fix 4: keys of shared contract D that the engine already has (the rest comes with Fix 5: power, feed, net, board) */
	jw_int(&w, "ts", s->utc); jw_uint(&w, "settings_version", s->revision); jw_dbl(&w, "target_c", s->eff_target_dC / 10.0, 1);
	jw_obj_begin(&w, "outputs");
	jw_arr_begin(&w, "fans"); for (unsigned i = 0; i < s->fan_count && i < CORE_MAX_FANS; i++) jw_bool(&w, NULL, s->fan[i]); jw_arr_end(&w);
	jw_bool(&w, "pad", s->pad); jw_bool(&w, "heater", s->heater); jw_bool(&w, "light", s->light);
	jw_obj_end(&w);
	jw_str(&w, "phase", phase_names[(unsigned)s->phase % 3]); jw_int(&w, "eff_target_dC", s->eff_target_dC);
	jw_bool(&w, "failsafe_settings", s->failsafe_settings);
	/* Fix 5g-5: `alarms` is now the contract-D list (it used to be this object; the object is `alarm_summary` now) */
	jw_arr_begin(&w, "alarms");
	for (unsigned i = 0; i < s->n_al; i++) {
		unsigned b = s->al[i].bit;
		jw_obj_begin(&w, NULL); jw_str(&w, "id", alarm_name(b)); jw_str(&w, "level", s->al[i].crit ? "CRITICAL" : "WARNING");
		jw_str(&w, "state", s->al[i].returned ? "returned" : "active"); jw_int(&w, "since", s->al[i].since); jw_bool(&w, "acked", s->al[i].acked);
		jw_str(&w, "text", b < sizeof alarm_texts / sizeof alarm_texts[0] ? alarm_texts[b] : ""); jw_obj_end(&w);
	}
	jw_arr_end(&w);
	jw_obj_begin(&w, "alarm_summary"); alarm_list(&w, "active", s->alarms); alarm_list(&w, "unacked", s->alarms_unacked);
	jw_uint(&w, "mask", s->alarms); jw_obj_end(&w);
	/* clock: synced = the HAL says the clock can be trusted (clock_ok). source: "rtc" = an RTC is configured and agrees, "system" = no RTC,
	 * "unsynced" = the clock is not trusted. offset_s = system minus RTC, null without a readable RTC. There is no NTP knowledge in the daemon. */
	jw_obj_begin(&w, "clock"); jw_bool(&w, "ok", s->clock_ok); jw_bool(&w, "synced", s->clock_ok);
	jw_str(&w, "source", !s->clock_ok ? "unsynced" : s->clock_rtc ? "rtc" : "system");
	if (s->clock_rtc && s->clock_rtc_ok) jw_int(&w, "offset_s", s->clock_offset_s); else jw_null(&w, "offset_s");
	jw_obj_end(&w);
	jw_obj_begin(&w, "board");
	if (s->board_device_id[0]) jw_str(&w, "device_id", s->board_device_id); else jw_null(&w, "device_id");
	if (s->board_firmware[0]) jw_str(&w, "firmware", s->board_firmware); else jw_null(&w, "firmware");
	jw_str(&w, "daemon", s->daemon_version); jw_null(&w, "agent");   /* the cloud agent adds its own version when it forwards the state */
	jw_uint(&w, "uptime_s", s->uptime_s);
	if (s->free_mem_valid) jw_uint(&w, "free_mem_kb", s->free_mem_kb); else jw_null(&w, "free_mem_kb");
	jw_uint(&w, "boot_count", s->boot_count); jw_obj_end(&w);
	jw_obj_begin(&w, "buzzer"); jw_bool(&w, "on", s->buzzer); jw_bool(&w, "muted", s->buzzer_muted);
	if (s->buzzer_muted_until) jw_int(&w, "muted_until", s->buzzer_muted_until); else jw_null(&w, "muted_until");   /* null: not muted, or muted until the next new alarm */
	jw_obj_end(&w);
	jw_bool(&w, "alarm_relay", s->alarm_relay);
	jw_obj_begin(&w, "power"); jw_bool(&w, "enabled", s->pw_enabled);
	if (s->pw_enabled) {
		jw_str(&w, "source", s->pw_source); jw_str(&w, "state", pw_state_name(s->pw_state)); jw_str(&w, "fault", pw_fault_name(s->pw_fault));
		jw_bool(&w, "grid_ok", s->pw_grid_ok); jw_bool(&w, "gen_ok", s->pw_gen_ok);
		jw_bool(&w, "eb_closed", s->pw_eb); jw_bool(&w, "gen_closed", s->pw_gen); jw_bool(&w, "gen_start", s->pw_gen_start);
		jw_uint(&w, "load_mask", s->pw_load_mask); jw_bool(&w, "restart_gate", s->pw_gate); jw_int(&w, "last_transfer_ts", s->pw_last_transfer_utc);
		jw_uint(&w, "gen_test_left_s", s->pw_gen_test_left_s);
	}
	jw_obj_end(&w);
	jw_obj_begin(&w, "feeders"); jw_bool(&w, "enabled", s->fd_enabled);
	jw_arr_begin(&w, "items");
	static const char *const feeder_ids[5] = { "main_feeder", "feed_line1", "feed_line2", "feed_line3", "feed_line4" };
	static const char *const feeder_labels[5] = { "Main feeder", "Feeder line 1", "Feeder line 2", "Feeder line 3", "Feeder line 4" };
	for (unsigned i = 0; i < 5; i++) { jw_obj_begin(&w, NULL); jw_str(&w, "id", feeder_ids[i]); jw_str(&w, "name", feeder_labels[i]); jw_bool(&w, "on", s->fd_enabled && s->feeder_on[i]); jw_obj_end(&w); }
	jw_arr_end(&w); jw_obj_end(&w);
	/* Fix 5g-6: contract D blocks. The older keys (outputs, sensors, control) stay as they were. */
	if (s->clock_ok) {
		civil_t c; char b[24];   /* IST = UTC+5:30 fixed, no DST (HAL clock_utc_to_ist) */
		clock_utc_to_ist(s->utc, &c); snprintf(b, sizeof b, "%04d-%02d-%02d %02d:%02d:%02d", c.year, c.mon, c.day, c.hour, c.min, c.sec); jw_str(&w, "ts_ist", b);
	} else jw_null(&w, "ts_ist");
	jw_uint(&w, "stage", s->stage); jw_str(&w, "cmd_source", s->cmd_src_set ? src_names[s->cmd_src & 3] : "auto");
	jw_arr_begin(&w, "fans");
	for (unsigned i = 0; i < CORE_MAX_FANS; i++) {
		static const char *const ctl_names[] = { "AUTO", "MANUAL_ON", "MANUAL_OFF" };
		jw_obj_begin(&w, NULL); jw_uint(&w, "id", i + 1); jw_bool(&w, "installed", s->fx[i].installed);
		jw_str(&w, "role", s->fx[i].role_temp ? "TEMP" : "CYCLE"); jw_str(&w, "mode", ctl_names[s->fx[i].ctl % 3]);
		jw_bool(&w, "desired", s->fx[i].desired); jw_bool(&w, "commanded", s->fx[i].commanded);
		if (s->fx[i].next_change_s >= 0) jw_int(&w, "next_change_s", s->fx[i].next_change_s); else jw_null(&w, "next_change_s");
		if (s->fx[i].manual_until) jw_int(&w, "manual_until", s->fx[i].manual_until); else jw_null(&w, "manual_until");
		jw_obj_end(&w);
	}
	jw_arr_end(&w);
	jw_obj_begin(&w, "pad"); jw_bool(&w, "on", s->pad); jw_str(&w, "reason", s->pad_reason); jw_obj_end(&w);
	jw_obj_begin(&w, "heater"); jw_bool(&w, "on", s->heater); jw_obj_end(&w);
	jw_obj_begin(&w, "lights"); jw_bool(&w, "on", s->light); jw_str(&w, "mode", s->light_manual ? "MANUAL" : "AUTO"); jw_obj_end(&w);
	jw_obj_begin(&w, "sensor");
	if (s->temp_valid) jw_dbl(&w, "temp", s->temp_dC / 10.0, 1); else jw_null(&w, "temp");
	if (s->rh_valid) jw_dbl(&w, "rh", s->rh_dPct / 10.0, 1); else jw_null(&w, "rh");
	jw_bool(&w, "valid", s->temp_valid);
	if (s->sensor_age_s >= 0) jw_int(&w, "age_s", s->sensor_age_s); else jw_null(&w, "age_s");
	jw_arr_begin(&w, "sensors");
	for (unsigned i = 0; i < s->n_sensors; i++) {
		jw_obj_begin(&w, NULL); jw_str(&w, "name", s->sensors[i].name);
		if (s->sensors[i].valid) jw_dbl(&w, "temp", s->sensors[i].t10 / 10.0, 1); else jw_null(&w, "temp");
		if (s->sensors[i].valid && s->sensors[i].rh_valid) jw_dbl(&w, "rh", s->sensors[i].rh10 / 10.0, 1); else jw_null(&w, "rh");
		jw_bool(&w, "valid", s->sensors[i].valid); jw_obj_end(&w);
	}
	jw_arr_end(&w); jw_obj_end(&w);
	/* net: the daemon has no network layer; the keys are there (so readers do not crash) and null. The cloud agent fills them in. */
	jw_obj_begin(&w, "net"); jw_null(&w, "eth0"); jw_null(&w, "ip"); jw_null(&w, "gw"); jw_null(&w, "dhcp"); jw_null(&w, "internet"); jw_null(&w, "cloud_ok"); jw_obj_end(&w);
	jw_arr_begin(&w, "sensors");
	for (unsigned i = 0; i < s->n_sensors; i++) {
		jw_obj_begin(&w, NULL); jw_str(&w, "name", s->sensors[i].name); jw_bool(&w, "valid", s->sensors[i].valid);
		jw_int(&w, "temp_dC", s->sensors[i].t10); jw_int(&w, "rh_dPct", s->sensors[i].rh10); jw_uint(&w, "age_s", s->sensors[i].age_s);
		jw_obj_end(&w);
	}
	jw_arr_end(&w);
	jw_obj_begin(&w, "control"); jw_bool(&w, "temp_valid", s->temp_valid); jw_int(&w, "temp_dC", s->temp_dC);
	jw_bool(&w, "rh_valid", s->rh_valid); jw_int(&w, "rh_dPct", s->rh_dPct); jw_obj_end(&w);
	jw_int(&w, "age_days", s->age_days); jw_bool(&w, "age_held", s->age_held);
	jw_bool(&w, "clock_ok", s->clock_ok); jw_int(&w, "utc", s->utc);
	jw_arr_begin(&w, "masks");
	for (unsigned i = 0; i < s->n_masks; i++) {
		out_name(&s->masks[i], nm, sizeof nm);
		jw_obj_begin(&w, NULL); jw_str(&w, "output", nm); jw_str(&w, "reason", s->masks[i].reason); jw_obj_end(&w);
	}
	jw_arr_end(&w);
	jw_uint(&w, "revision", s->revision); jw_uint(&w, "boot_count", s->boot_count);
	jw_uint(&w, "log_write_errors", s->log_write_errors);
	jw_uint(&w, "safe_write_errors", s->safe_write_errors);
	jw_str(&w, "io_backend", s->io_backend); jw_str(&w, "log_backend", s->log_backend);
	jw_uint(&w, "uptime_s", s->uptime_s); jw_uint(&w, "loop_lag_ms", s->loop_lag_ms); jw_uint(&w, "loop_lag_max_ms", s->loop_lag_max_ms);
	jw_bool(&w, "healthy", s->healthy);
	jw_obj_end(&w);
	return jw_finish(&w);
}

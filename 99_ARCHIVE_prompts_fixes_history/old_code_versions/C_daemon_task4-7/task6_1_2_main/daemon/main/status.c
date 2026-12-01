#include <stdio.h>
#include "status.h"
#include "json_out.h"
static const char *const alarm_names[] = { "critical_heat", "sensor_lost", "fan_fail_suspect", "sump_low", "heater_hw_fault", "bad_settings" };
const char *alarm_name(unsigned bit) { return bit < sizeof alarm_names / sizeof alarm_names[0] ? alarm_names[bit] : "unknown"; }
static const char *const phase_names[] = { "normal", "critical", "sensor_lost" };
static const char *const src_names[] = { "auto", "schedule", "cloud", "local" };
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
	jw_obj_begin(&w, "outputs");
	jw_arr_begin(&w, "fans"); for (unsigned i = 0; i < s->fan_count && i < CORE_MAX_FANS; i++) jw_bool(&w, NULL, s->fan[i]); jw_arr_end(&w);
	jw_bool(&w, "pad", s->pad); jw_bool(&w, "heater", s->heater); jw_bool(&w, "light", s->light);
	jw_obj_end(&w);
	jw_str(&w, "phase", phase_names[(unsigned)s->phase % 3]); jw_int(&w, "eff_target_dC", s->eff_target_dC);
	jw_bool(&w, "failsafe_settings", s->failsafe_settings);
	jw_obj_begin(&w, "alarms"); alarm_list(&w, "active", s->alarms); alarm_list(&w, "unacked", s->alarms_unacked);
	jw_uint(&w, "mask", s->alarms); jw_obj_end(&w);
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
	jw_str(&w, "io_backend", s->io_backend); jw_str(&w, "log_backend", s->log_backend);
	jw_uint(&w, "uptime_s", s->uptime_s); jw_uint(&w, "loop_lag_ms", s->loop_lag_ms); jw_uint(&w, "loop_lag_max_ms", s->loop_lag_max_ms);
	jw_bool(&w, "healthy", s->healthy);
	jw_obj_end(&w);
	return jw_finish(&w);
}

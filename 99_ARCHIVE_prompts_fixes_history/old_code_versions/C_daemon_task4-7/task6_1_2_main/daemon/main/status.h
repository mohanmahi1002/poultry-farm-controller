#ifndef STATUS_H
#define STATUS_H
#include "cmdq.h"
#include "hal_glue.h"
typedef struct {
	run_mode_t mode; cmd_source_t mode_source; int64_t mode_expiry_utc; uint8_t n_overrides;
	bool fan[CORE_MAX_FANS]; uint8_t fan_count; bool pad, heater, light;
	core_phase_t phase; int16_t eff_target_dC; bool failsafe_settings;
	uint32_t alarms, alarms_unacked;
	glue_sensor_t sensors[GLUE_MAX_SENSORS]; uint8_t n_sensors;
	bool temp_valid, rh_valid; int16_t temp_dC, rh_dPct;
	int32_t age_days; bool age_held; bool clock_ok; int64_t utc;
	cmdq_mask_t masks[CMDQ_MAX_MASKS]; uint8_t n_masks;
	uint32_t revision, boot_count, log_write_errors;
	char io_backend[16], log_backend[16];
	uint32_t uptime_s, loop_lag_ms, loop_lag_max_ms, late_ticks; uint64_t ticks;
	bool healthy; uint32_t unhealthy_ticks, wd_kicks;
} daemon_status_t;
const char *alarm_name(unsigned bit);       /* bit index 0.. */
int status_to_json(const daemon_status_t *s, char *buf, size_t n);   /* length or -1 */
#endif

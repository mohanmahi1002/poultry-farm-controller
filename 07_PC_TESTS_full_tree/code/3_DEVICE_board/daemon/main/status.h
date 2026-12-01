#ifndef STATUS_H
#define STATUS_H
#include "cmdq.h"
#include "hal_glue.h"
#include "power_wire.h"
#include "feed_wire.h" /* retained for legacy module unit tests; not used by live daemon */
#include "alarm_wire.h"
typedef struct {
	run_mode_t mode; cmd_source_t mode_source; int64_t mode_expiry_utc; uint8_t n_overrides;
	bool fan[CORE_MAX_FANS]; uint8_t fan_count; bool pad, heater, light;
	core_phase_t phase; int16_t eff_target_dC; bool failsafe_settings;
	uint32_t alarms, alarms_unacked; bool buzzer, alarm_relay, buzzer_muted;   /* Fix 5b */
	glue_sensor_t sensors[GLUE_MAX_SENSORS]; uint8_t n_sensors;
	bool temp_valid, rh_valid; int16_t temp_dC, rh_dPct;
	int32_t age_days; bool age_held; bool clock_ok; int64_t utc;
	cmdq_mask_t masks[CMDQ_MAX_MASKS]; uint8_t n_masks;
	uint32_t revision, boot_count, log_write_errors, safe_write_errors;
	char io_backend[16], log_backend[16];
	uint32_t uptime_s, loop_lag_ms, loop_lag_max_ms, late_ticks; uint64_t ticks;
	bool healthy; uint32_t unhealthy_ticks, wd_kicks;
	bool pl_enabled; uint32_t pl_toggles, pl_errors;   /* Fix 5e: PL heartbeat */
	/* Fix 5c: power / ATS (enabled = the 5 power channels exist in io_map.json) */
	bool pw_enabled, pw_grid_ok, pw_gen_ok, pw_eb, pw_gen, pw_gen_start, pw_gate; ats_state_t pw_state; ats_fault_t pw_fault;
	char pw_source[5]; uint8_t pw_load_mask; int64_t pw_last_transfer_utc; uint32_t pw_gen_test_left_s;   /* Fix 5g-4 */
	/* Five independent manual feeder outputs; no feeder sensors, sequence or schedule. */
	bool fd_enabled, feeder_on[5];
	/* Deprecated legacy fields retained for binary/source compatibility with archived tests. Live status uses fd_enabled + feeder_on[5]. */
	bool fd_m1, fd_m4, fd_hopper_high, fd_hopper_low, fd_pan_full, fd_overload, fd_in_window; feed_state_t fd_state;
	uint8_t fd_blocks, fd_sensor_fault, fd_starts_hour, fd_fails; int64_t fd_last_start_utc; char fd_last_stop[16]; int64_t fd_next_utc;
	/* Fix 5g-5: contract D alarms[] = what the alarm module has ACTIVE (or returned and waiting for an ack) */
	uint8_t n_al; struct { uint8_t bit; bool crit, acked, returned; int64_t since; } al[AW_CHANNELS];
	/* Fix 5g-5: contract D clock{} and board{} */
	bool clock_rtc, clock_rtc_ok; int64_t clock_offset_s;
	/* Fix 5g-6: contract D fans[16], pad, lights, stage, sensor, cmd_source, buzzer.muted_until */
	struct { bool installed, role_temp, desired, commanded; uint8_t ctl; int32_t next_change_s; int64_t manual_until; } fx[CORE_MAX_FANS];   /* ctl 0 AUTO 1 MANUAL_ON 2 MANUAL_OFF; next_change_s -1 = unknown; manual_until 0 = none */
	uint8_t stage; char pad_reason[24]; bool light_manual; int64_t buzzer_muted_until; int32_t sensor_age_s; bool cmd_src_set; uint8_t cmd_src;
	char daemon_version[16]; char board_device_id[40], board_firmware[40]; uint32_t free_mem_kb; bool free_mem_valid;
} daemon_status_t;
const char *alarm_name(unsigned bit);       /* bit index 0.. */
int status_to_json(const daemon_status_t *s, char *buf, size_t n);   /* length or -1 */
#endif

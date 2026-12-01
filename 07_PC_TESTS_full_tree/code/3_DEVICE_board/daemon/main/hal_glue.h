#ifndef HAL_GLUE_H
#define HAL_GLUE_H
/* The ONLY module that includes HAL headers. Also owns daemon.json parsing. */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "core.h"
#include "daemon_api.h"
#define GLUE_MAX_SENSORS 4
typedef struct {
	char data_dir[200], log_dir[200], http_bind[48]; int http_port; http_auth_t http_auth;
	bool sim;
	char io_map[200], io_backend[32], vsensor_script[200], modbus_cfg[200], wd_device[200];
	uint32_t wd_timeout_s;
	char clock_i2c_dev[64]; uint8_t clock_addr;   /* DS3231; "" = no RTC (system time only) */
	char fan_fmt[24], ch_pad[24], ch_heater[24], ch_light[24], ch_sump[24], ch_heater_hw[24];
	char ch_pl_hb[24];                         /* Fix 5e: PL heartbeat output (optional; absent = no heartbeat) */
	char ch_buzzer[24], ch_alarm_relay[24];   /* Fix 5b: logical alarm state (active_low is in io_map.json) */
	char ch_eb[24], ch_gen[24], ch_gen_start[24], ch_eb_sense[24], ch_gen_sense[24];   /* Fix 5c: ATS. Outputs must be "hold":true in io_map.json */
	char ch_feeder[5][24]; /* Main feeder + four feeder lines; output-only, manual ON/OFF */
	char board_device_id[40], board_firmware[40];   /* Fix 5g-5: optional daemon.json board.device_id / board.firmware, shown in the state's board{} ("" = null) */
	char control_sensor[24]; uint32_t sensor_max_age_s;
	int tz_offset_min;
	uint32_t csv_max_bytes; uint8_t csv_keep; bool prefer_sqlite;
} daemon_cfg_t;
void cfg_defaults(daemon_cfg_t *c, bool sim);
int  cfg_load(const char *path, bool sim, daemon_cfg_t *c, char *err, size_t en);   /* path may be NULL */
int  cfg_check_real(const daemon_cfg_t *c, char *err, size_t en);                   /* refuses TODO_USER */

typedef struct { char name[24]; bool valid; int16_t t10, rh10; bool rh_valid; uint32_t age_s; } glue_sensor_t;
typedef struct {
	core_inputs_t in;
	glue_sensor_t sensors[GLUE_MAX_SENSORS]; uint8_t n_sensors;
	bool sensor_poll_err;
	int64_t utc; bool clock_ok; int32_t age_days; bool age_held;
	bool io_ok;                 /* sump + heater_hw channels read without error */
} glue_snapshot_t;

typedef struct hal_glue hal_glue_t;
hal_glue_t *glue_create(const daemon_cfg_t *c);
int  glue_open_io(hal_glue_t *g, char *err, size_t en);          /* outputs go safe on open */
int  glue_check_channels(const hal_glue_t *g, uint8_t fan_count, char *err, size_t en);
int  glue_open_modbus(hal_glue_t *g, char *err, size_t en);      /* real: allow_todo=false. sim: opens vsensor */
int  glue_check_control_sensor(hal_glue_t *g, char *err, size_t en);
int  glue_open_clock(hal_glue_t *g, char *err, size_t en);
int  glue_open_watchdog(hal_glue_t *g, char *err, size_t en);
int  glue_read(hal_glue_t *g, uint32_t now_ms, int64_t batch_start_utc, int32_t last_age_days, glue_snapshot_t *s);
int  glue_write(hal_glue_t *g, const core_outputs_t *o, uint8_t fan_count);   /* tries all, <0 if any failed */
void glue_disarm_wd(hal_glue_t *g);                              /* wd_close(disarm=true) */
int  glue_write_alarm(hal_glue_t *g, bool buzzer, bool relay);   /* Fix 5b; channels optional in sim, required in real */
/* Fix 5c: power / ATS channels. All five exist = power control on; none = off; some = startup error (glue_check_channels). */
bool glue_power_present(const hal_glue_t *g);
int  glue_read_power(hal_glue_t *g, bool *grid_ok, bool *gen_ok);   /* <0 if a read failed: that value is left unchanged */
int  glue_read_contactors(hal_glue_t *g, bool *eb, bool *gen, bool *gen_start);   /* levels read back from the held outputs (boot sync) */
int  glue_write_power(hal_glue_t *g, bool eb, bool gen, bool gen_start);
/* Five feeder outputs only; no feeder sensor inputs or automatic controller. */
bool glue_feed_present(const hal_glue_t *g);
int  glue_write_feeders(hal_glue_t *g, const bool on[5]);
int  glue_safe(hal_glue_t *g);                                   /* io_all_safe; 0 ok or <0 */
void glue_wd_kick(hal_glue_t *g);
void glue_pl_toggle(hal_glue_t *g);         /* Fix 5e: call only on a healthy tick, same place as glue_wd_kick */
bool glue_pl_present(const hal_glue_t *g);
uint32_t glue_pl_toggles(const hal_glue_t *g);
uint32_t glue_pl_errors(const hal_glue_t *g);
uint32_t glue_wd_kicks(const hal_glue_t *g);
bool glue_wd_disarmed(const hal_glue_t *g);
const char *glue_backend(const hal_glue_t *g);
int  glue_close(hal_glue_t *g, bool disarm_wd);
void *glue_io_handle(hal_glue_t *g);   /* tests only (io_t *) */
void *glue_clock_handle(hal_glue_t *g); /* tests only (hal_clock_t *) */
/* Fix 5g-2: set the clock. 0 = system time set (and the RTC written when one is configured); 1 = sim: nothing changed (the host clock is never
 * touched in --sim); 2 = system time set but the RTC write failed (err says why); <0 = system time NOT set (err says why, e.g. not root). */
int  glue_sync_clock(hal_glue_t *g, int64_t utc, char *err, size_t en);
/* Fix 5g-5: what the HAL knows about the clock, for the state's clock{}. *rtc_cfg = an RTC is configured; *rtc_ok = it was read, OSF clear;
 * *skew_s = system minus RTC seconds (only meaningful when *rtc_ok). */
void glue_clock_info(const hal_glue_t *g, bool *rtc_cfg, bool *rtc_ok, int64_t *skew_s);
#ifdef GLUE_TEST_HOOKS
void glue_test_set_clock_setter(int (*fn)(int64_t));    /* tests only: replaces clock_set_system(); NULL = the real one */
void glue_test_fail_writes(hal_glue_t *g, bool fail);   /* tests only: every glue_write fails */
#endif
#endif

#ifndef HAL_GLUE_H
#define HAL_GLUE_H
/* The ONLY module that includes HAL headers. Also owns daemon.json parsing. */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "core.h"
#define GLUE_MAX_SENSORS 4
typedef struct {
	char data_dir[200], log_dir[200], http_bind[48]; int http_port;
	bool sim;
	char io_map[200], io_backend[32], vsensor_script[200], modbus_cfg[200], wd_device[200];
	uint32_t wd_timeout_s;
	char fan_fmt[24], ch_pad[24], ch_heater[24], ch_light[24], ch_sump[24], ch_heater_hw[24];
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
void glue_safe(hal_glue_t *g);                                   /* io_all_safe */
void glue_wd_kick(hal_glue_t *g);
uint32_t glue_wd_kicks(const hal_glue_t *g);
bool glue_wd_disarmed(const hal_glue_t *g);
const char *glue_backend(const hal_glue_t *g);
void glue_close(hal_glue_t *g, bool disarm_wd);
void *glue_io_handle(hal_glue_t *g);   /* tests only (io_t *) */
void *glue_clock_handle(hal_glue_t *g); /* tests only (hal_clock_t *) */
#endif

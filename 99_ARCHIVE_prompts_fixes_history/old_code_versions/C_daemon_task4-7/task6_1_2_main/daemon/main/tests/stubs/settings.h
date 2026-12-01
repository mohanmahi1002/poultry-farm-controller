#ifndef SETTINGS_H
#define SETTINGS_H
#include "core.h"
#include "daemon_types.h"
#define SETTINGS_SCHEMA_VERSION 1
typedef struct {
	core_settings_t core;
	uint32_t schema_version, revision;
	uint32_t sample_interval_s;    /* log sample period */
	uint32_t manual_default_s;     /* default 1800 */
	uint32_t manual_max_s;         /* default 14400 */
	uint32_t retention_days;
} app_settings_t;
typedef enum { SET_SRC_FILE = 0, SET_SRC_BAK = 1, SET_SRC_DEFAULTS = 2 } settings_origin_t;
typedef struct { char clamped[256]; char unknown[256]; char err[96]; settings_origin_t origin; } settings_report_t;
void settings_defaults(app_settings_t *s);
int  settings_parse(const char *json, size_t len, app_settings_t *out, settings_report_t *rep); /* 0 ok, <0 rejected */
int  settings_load(const char *dir, app_settings_t *out, settings_report_t *rep);              /* never fails */
int  settings_save(const char *dir, const app_settings_t *s);                                  /* atomic */
int  settings_to_json(const app_settings_t *s, char *buf, size_t n);
extern int settings_test_crash_after_tmp;
#endif

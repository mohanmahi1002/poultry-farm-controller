#ifndef SETTINGS_H
#define SETTINGS_H
#include "core.h"
#include "daemon_types.h"
#define SETTINGS_SCHEMA_VERSION 1
typedef struct {
	core_settings_t core;
	uint32_t schema_version;       /* of the loaded file, migrated to current */
	uint32_t revision;             /* +1 on every accepted change */
	uint32_t sample_interval_s;    /* log sample period */
	uint32_t manual_default_s;     /* default 1800 */
	uint32_t manual_max_s;         /* default 14400 */
	uint32_t retention_days;
} app_settings_t;
typedef enum { SET_SRC_FILE = 0, SET_SRC_BAK = 1, SET_SRC_DEFAULTS = 2 } settings_origin_t;
typedef struct {
	char clamped[256];             /* "name1,name2,..." */
	char unknown[256];
	char err[96];                  /* reason when a call returns <0 */
	settings_origin_t origin;
} settings_report_t;
void settings_defaults(app_settings_t *s);
/* parse JSON text over base (fields missing in the JSON keep base values' defaults, see schema doc);
 * 0 = ok (maybe clamped), <0 = rejected, *out untouched on reject. */
int  settings_parse(const char *json, size_t len, app_settings_t *out, settings_report_t *rep);
int  settings_load(const char *dir, app_settings_t *out, settings_report_t *rep);   /* never fails: file, .bak, defaults */
int  settings_save(const char *dir, const app_settings_t *s);                       /* atomic; <0 on error */
int  settings_to_json(const app_settings_t *s, char *buf, size_t n);                /* bytes or <0 */
extern int settings_test_crash_after_tmp;
#endif

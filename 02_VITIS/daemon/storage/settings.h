#ifndef SETTINGS_H
#define SETTINGS_H
#include "core.h"
#include "daemon_types.h"
#define SETTINGS_SCHEMA_VERSION 2
#define SETTINGS_MAX_FEED_SCHEDULE 6
typedef struct { uint16_t minute_of_day; uint32_t duration_s; } settings_feed_schedule_t;
typedef struct {
	core_settings_t core;
	uint32_t schema_version;       /* of the loaded file, migrated to current */
	uint32_t revision;             /* +1 on every accepted change */
	uint32_t sample_interval_s;    /* log sample period */
	uint32_t manual_default_s;     /* default 14400 (4 h) */
	uint32_t manual_max_s;         /* default 14400 */
	uint32_t retention_days;
	/* Fix 3 (schema v2), appended at the end. The per-fan block itself lives in core.fan_cfg[] / core.light_prog[]. */
	int16_t fan_offset_dC[CORE_MAX_FANS]; /* per-fan temperature offset (0.1 degC), STORED ONLY: core does not use it yet */
	char flock_start_date[11];          /* local ISO date YYYY-MM-DD; empty = not configured */
	int16_t safe_min_dC, safe_max_dC;   /* allowed control-sensor range, 0.1 C */
	char engine_stop_mode[8];           /* only "amf" is supported until board stop wiring is commissioned */
	uint8_t feed_schedule_count;
	settings_feed_schedule_t feed_schedule[SETTINGS_MAX_FEED_SCHEDULE];
} app_settings_t;
typedef enum { SET_SRC_FILE = 0, SET_SRC_BAK = 1, SET_SRC_DEFAULTS = 2 } settings_origin_t;
typedef struct {
	char clamped[256];             /* "name1,name2,..." */
	char unknown[256];
	char err[96];                  /* reason when a call returns <0 */
	settings_origin_t origin;
} settings_report_t;
/* Result codes of settings_put() (the HTTP layer maps them: INVALID -> 422, STALE -> 409, NO_BASE -> 428/400). */
#define SET_PUT_OK       0
#define SET_PUT_INVALID (-1)   /* bad JSON, wrong type, structural error: nothing applied, reason in rep->err */
#define SET_PUT_STALE   (-2)   /* base_version != current version: someone else changed the settings first */
#define SET_PUT_NO_BASE (-3)   /* no base_version / version in the document: refused (never a silent reset) */
void settings_defaults(app_settings_t *s);
/* parse JSON text over base (fields missing in the JSON keep base values' defaults, see schema doc);
 * 0 = ok (maybe clamped), <0 = rejected, *out untouched on reject. */
int  settings_parse(const char *json, size_t len, app_settings_t *out, settings_report_t *rep);
/* API / cloud / HMI settings change (Fix 3). The document MUST carry the version it was based on (`base_version`;
 * `version` or `revision` are accepted as aliases). Fields present are applied OVER `cur` (merge); fields absent keep
 * their current value, so a partial document can never reset other settings. Arrays `curve`, `lights`, `light_prog`
 * replace the whole array; `fans` merges per fan id. On success *out = merged settings with revision = cur->revision + 1
 * (the caller then validates channels and calls settings_save). *out is untouched on any error. */
int  settings_put(const app_settings_t *cur, const char *json, size_t len, app_settings_t *out, settings_report_t *rep);
/* Translate the supported, unit-documented subset of website contract-E into native schema v2 JSON.
 * Unsupported contract fields are rejected (never silently discarded). Returns bytes or <0 with err. */
int  settings_contract_e_to_native(const char *json, size_t len, char *out, size_t cap, char *err, size_t en);
int  settings_flock_date_to_utc(const char *date, int tz_offset_min, int64_t *utc_out);
int  settings_load(const char *dir, app_settings_t *out, settings_report_t *rep);   /* never fails: file, .bak, defaults */
int  settings_save(const char *dir, const app_settings_t *s);                       /* atomic; <0 on error */
int  settings_to_json(const app_settings_t *s, char *buf, size_t n);                /* bytes or <0 */
extern int settings_test_crash_after_tmp;
#endif

#ifndef LOGSTORE_H
#define LOGSTORE_H
#include "daemon_types.h"
typedef struct { const char *dir; bool prefer_sqlite; uint32_t retention_days; uint32_t csv_max_bytes; uint8_t csv_keep; } logstore_cfg_t;
typedef struct { int64_t utc; int16_t temp_c10; int16_t rh10; uint32_t outputs_mask; uint32_t alarms_mask; run_mode_t mode; } log_sample_t;
int  logstore_open(const logstore_cfg_t *c);
void logstore_close(void);
uint64_t log_event(uint8_t level, const char *code, const char *text);   /* seq, 0 on write failure */
int  log_events_since(uint64_t seq, int max, daemon_event_t *out);
int  logstore_sample(const log_sample_t *s);
void logstore_housekeeping(int64_t now_utc);
uint32_t logstore_write_errors(void);
uint64_t logstore_last_seq(void);
const char *logstore_backend_name(void);
#endif

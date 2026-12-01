#ifndef STATE_STORE_H
#define STATE_STORE_H
#include "daemon_types.h"
#define STATE_MAX_OVERRIDES 16
typedef struct { out_kind_t out; uint8_t index; bool on; cmd_source_t source; int64_t expiry_utc; } saved_override_t;
typedef struct {
	uint32_t version;
	run_mode_t mode;
	cmd_source_t mode_source; int64_t mode_expiry_utc;     /* for MANUAL; 0 when AUTO */
	saved_override_t ov[STATE_MAX_OVERRIDES]; uint8_t n_ov;
	int64_t batch_start_utc; int32_t last_age_days;
	uint32_t revision, boot_count; bool clean_shutdown; uint8_t lead_fan;
} persist_state_t;
void state_defaults(persist_state_t *p);
int  state_load(const char *dir, persist_state_t *p);          /* 0 ok, 1 used .bak, 2 defaults (missing/corrupt) */
int  state_save(const char *dir, const persist_state_t *p);    /* atomic; <0 on error */
int  state_prune_expired(persist_state_t *p, int64_t now_utc); /* returns number removed; MANUAL with nothing left and expired -> AUTO */
int32_t compute_age_days(int64_t batch_start_utc, int64_t now_utc, bool clock_ok, int32_t last_age_days, bool *held);
#endif

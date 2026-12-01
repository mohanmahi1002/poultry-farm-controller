#ifndef CMDQ_H
#define CMDQ_H
/* Command queue + override table. Single thread, fixed storage, no malloc. */
#include "daemon_api.h"
#include "state_store.h"
#include "core.h"
#define CMDQ_RING 16
#define CMDQ_MAX_MASKS 12
typedef struct { daemon_cmd_t cmd; int64_t exp_utc; } cmdq_item_t;
typedef struct { out_kind_t out; uint8_t index; const char *reason; } cmdq_mask_t;
typedef struct { bool crit_heat, sump_low, heater_fault; } cmdq_safety_t;
typedef struct {
	cmdq_item_t ring[CMDQ_RING]; uint8_t head, count;
	run_mode_t mode; cmd_source_t mode_source; int64_t mode_expiry_utc;
	saved_override_t ov[STATE_MAX_OVERRIDES]; uint8_t n_ov;
	uint32_t def_s, max_s; uint8_t fan_count;
	bool ack_pending;
} cmdq_t;
void cmdq_init(cmdq_t *q, uint32_t def_s, uint32_t max_s, uint8_t fan_count);
void cmdq_set_limits(cmdq_t *q, uint32_t def_s, uint32_t max_s, uint8_t fan_count);  /* drops overrides of removed fans */
int  cmdq_submit(cmdq_t *q, const daemon_cmd_t *c, int64_t now_utc, char *err, size_t en);
int  cmdq_apply(cmdq_t *q, int64_t now_utc);      /* drain ring, returns number applied */
int  cmdq_expire(cmdq_t *q, int64_t now_utc);     /* returns number of expiries (logs an event on manual expiry) */
bool cmdq_take_ack(cmdq_t *q);
/* Applies overrides (MANUAL only) then the safety pass (always). Returns number of masks. */
int  cmdq_resolve(const cmdq_t *q, core_outputs_t *out, const cmdq_safety_t *sf, cmdq_mask_t *m, int max);
void cmdq_export(const cmdq_t *q, persist_state_t *p);
void cmdq_import(cmdq_t *q, const persist_state_t *p, int64_t now_utc);
#endif

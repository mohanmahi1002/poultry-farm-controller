#ifndef CMDQ_H
#define CMDQ_H
/* Command queue + override table. Single thread, fixed storage, no malloc. */
#include "daemon_api.h"
#include "state_store.h"
#include "core.h"
#define CMDQ_RING 16
#define CMDQ_MAX_MASKS 12
#define CMDQ_RES 32                       /* remembered results of tagged commands */
typedef struct { daemon_cmd_t cmd; int64_t exp_utc; } cmdq_item_t;
typedef struct { out_kind_t out; uint8_t index; const char *reason; } cmdq_mask_t;
typedef struct { bool crit_heat, sump_low, heater_fault; } cmdq_safety_t;
typedef struct { uint32_t tag; uint8_t st; int64_t utc; } cmdq_res_t;   /* st: DAEMON_CMD_PENDING/APPLIED/DROPPED */
typedef struct { bool pending[5], on[5]; uint32_t tag[5]; } cmdq_feeders_t; /* five independent manual feeder outputs; latched until next command */
typedef struct { bool start, reset; uint32_t dur_s, start_tag, reset_tag; } cmdq_power_t;   /* Fix 5g-4: one-shot ATS requests of one tick */
typedef struct { bool all; uint8_t n; struct { uint8_t bit; uint32_t tag; } r[CMDQ_RING]; } cmdq_ack_t;   /* Fix 5g-5: ack requests of one tick: all, and/or single alarms (bit + command tag) */
typedef struct {
	cmdq_res_t res[CMDQ_RES]; uint8_t res_head;
	cmdq_item_t ring[CMDQ_RING]; uint8_t head, count;
	run_mode_t mode; cmd_source_t mode_source; int64_t mode_expiry_utc;
	saved_override_t ov[STATE_MAX_OVERRIDES]; uint8_t n_ov;
	uint32_t def_s, max_s; uint8_t fan_count;
	bool ack_pending; cmdq_ack_t ack;
	cmd_source_t last_src; bool last_src_set;           /* Fix 5g-6: source of the last command that was applied (state cmd_source); not saved */
	bool mute_pending; uint32_t mute_min;   /* Fix 5g-1 */
	cmdq_feeders_t feeders;                              /* manual feeder outputs */
	cmdq_power_t pwr;                                   /* Fix 5g-4 */
	bool sync_pending; int64_t sync_utc; uint32_t sync_tag;   /* Fix 5g-2 */
} cmdq_t;
void cmdq_init(cmdq_t *q, uint32_t def_s, uint32_t max_s, uint8_t fan_count);
void cmdq_set_limits(cmdq_t *q, uint32_t def_s, uint32_t max_s, uint8_t fan_count);  /* drops overrides of removed fans */
int  cmdq_submit(cmdq_t *q, const daemon_cmd_t *c, int64_t now_utc, char *err, size_t en);
int  cmdq_apply(cmdq_t *q, int64_t now_utc);      /* drain ring, returns number applied */
int  cmdq_expire(cmdq_t *q, int64_t now_utc);     /* returns number of expiries (logs an event on manual expiry) */
bool cmdq_take_ack(cmdq_t *q);                    /* true if an "ack ALL" was requested (single-alarm acks: cmdq_take_ack_req) */
bool cmdq_take_ack_req(cmdq_t *q, cmdq_ack_t *a);   /* Fix 5g-5: one-shot; true if any ack request (all or single) was queued */
bool cmdq_take_feeders(cmdq_t *q, cmdq_feeders_t *f); /* one-shot changes; resulting ON/OFF states are latched in daemon */
bool cmdq_take_power(cmdq_t *q, cmdq_power_t *p);   /* Fix 5g-4: one-shot */
bool cmdq_take_sync(cmdq_t *q, int64_t *epoch, uint32_t *tag);   /* Fix 5g-2: one-shot */
void cmdq_fail_tag(cmdq_t *q, uint32_t tag, int64_t now);         /* Fix 5g-2: an applied command could not be carried out -> DAEMON_CMD_DROPPED */
bool cmdq_take_mute(cmdq_t *q, uint32_t *mute_min);   /* Fix 5g-1: one-shot, like take_ack */
int  cmdq_result(const cmdq_t *q, uint32_t tag, int64_t *applied_utc);   /* DAEMON_CMD_* */
/* Applies overrides (MANUAL only) then the safety pass (always). Returns number of masks. */
int  cmdq_resolve(const cmdq_t *q, core_outputs_t *out, const cmdq_safety_t *sf, cmdq_mask_t *m, int max);
void cmdq_export(const cmdq_t *q, persist_state_t *p);
void cmdq_import(cmdq_t *q, const persist_state_t *p, int64_t now_utc);
#endif

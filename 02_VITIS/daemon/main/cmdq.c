#include <stdio.h>
#include <string.h>
#include "cmdq.h"
#include "logstore.h"
static void seterr(char *e, size_t n, const char *m) { if (e && n) snprintf(e, n, "%s", m); }
static unsigned source_rank(cmd_source_t s)
{
	switch (s) {
	case SRC_LOCAL_AUTO: return 0;
	case SRC_ONLINE_WEB: return 1;
	case SRC_UART_HMI: case SRC_ETH_CTRL: return 2;
	default: return 0;
	}
}
static bool manual_active(const cmdq_t *q, int64_t now) { return q->mode == MODE_MANUAL && q->mode_expiry_utc > now; }
static int find_ov(const cmdq_t *q, out_kind_t o, uint8_t idx)
{
	for (int i = 0; i < q->n_ov; i++) if (q->ov[i].out == o && q->ov[i].index == idx) return i;
	return -1;
}
static bool is_out_cmd(const daemon_cmd_t *c) { return c->type == CMD_SET_OUTPUT || c->type == CMD_CLEAR_OUTPUT; }
static bool claims(const daemon_cmd_t *c) { return c->type == CMD_SET_OUTPUT || (c->type == CMD_SET_MODE && c->mode == MODE_MANUAL); }
static bool touches_state(const daemon_cmd_t *c)
{
	return c->type == CMD_SET_MODE || c->type == CMD_SET_OUTPUT || c->type == CMD_CLEAR_OUTPUT || c->type == CMD_CLEAR_OVERRIDES;   /* feed / alarm / clock commands have no precedence rule */
}
/* true = rejected. Equal rank may replace; only a strictly lower rank is refused. */
static bool rejected(const cmdq_t *q, const daemon_cmd_t *c, int64_t now)
{
	cmd_source_t need = SRC_LOCAL_AUTO;
	if (!touches_state(c)) return false;
	if (manual_active(q, now)) need = q->mode_source;
	if (c->type == CMD_CLEAR_OVERRIDES || (c->type == CMD_SET_MODE && c->mode == MODE_AUTO))
		for (int i = 0; i < q->n_ov; i++) if (q->ov[i].expiry_utc > now && source_rank(q->ov[i].source) > source_rank(need)) need = q->ov[i].source;
	if (is_out_cmd(c)) {
		int i = find_ov(q, c->out, c->index);
		if (i >= 0 && q->ov[i].expiry_utc > now && source_rank(q->ov[i].source) > source_rank(need)) need = q->ov[i].source;
	}
	return source_rank(c->source) < source_rank(need);
}
static bool pending_blocks(const cmdq_t *q, const daemon_cmd_t *c)
{
	if (!touches_state(c)) return false;
	for (int i = 0; i < q->count; i++) {
		const daemon_cmd_t *p = &q->ring[(q->head + i) % CMDQ_RING].cmd;
		if (claims(p) && source_rank(p->source) > source_rank(c->source)) return true;
	}
	return false;
}
void cmdq_init(cmdq_t *q, uint32_t def_s, uint32_t max_s, uint8_t fan_count)
{
	memset(q, 0, sizeof *q);
	q->mode = MODE_AUTO; q->mode_source = SRC_LOCAL_AUTO;
	cmdq_set_limits(q, def_s, max_s, fan_count);
}
void cmdq_set_limits(cmdq_t *q, uint32_t def_s, uint32_t max_s, uint8_t fan_count)
{
	int k = 0;
	if (max_s == 0) max_s = 1;
	if (def_s == 0 || def_s > max_s) def_s = max_s;
	q->def_s = def_s; q->max_s = max_s; q->fan_count = fan_count;
	for (int i = 0; i < q->n_ov; i++)
		if (q->ov[i].out != OUT_FAN || q->ov[i].index < fan_count) q->ov[k++] = q->ov[i];
	q->n_ov = (uint8_t)k;
}
static int validate(const cmdq_t *q, const daemon_cmd_t *c, char *e, size_t en)
{
	if ((int)c->source < SRC_LOCAL_AUTO || c->source > SRC_ETH_CTRL) { seterr(e, en, "bad source"); return DAEMON_ERR_BADARG; }
	switch (c->type) {
	case CMD_SET_MODE: if (c->mode != MODE_AUTO && c->mode != MODE_MANUAL) break; return 0;
	case CMD_SET_OUTPUT: case CMD_CLEAR_OUTPUT:
		if ((int)c->out < OUT_FAN || c->out > OUT_LIGHT) break;
		if (c->out == OUT_FAN ? c->index >= q->fan_count : c->index != 0) { seterr(e, en, "bad output index"); return DAEMON_ERR_BADARG; }
		return 0;
	case CMD_CLEAR_OVERRIDES: return 0;
	case CMD_ACK_ALARMS:
		if (c->alarm_mask & (c->alarm_mask - 1u)) { seterr(e, en, "alarm_mask must be 0 (all) or exactly one alarm"); return DAEMON_ERR_BADARG; }
		return 0;
	case CMD_FEED_START: case CMD_FEED_STOP: case CMD_FEED_RESET: seterr(e, en, "legacy automatic feeder commands are disabled; use set_feeder ON/OFF"); return DAEMON_ERR_BADARG;
	case CMD_SET_FEEDER: if (c->feeder_index >= 5) { seterr(e, en, "feeder_index must be 0..4"); return DAEMON_ERR_BADARG; } return 0;
	case CMD_GEN_START: case CMD_POWER_RESET: return 0;
	case CMD_SYNC_CLOCK: if (c->epoch < SYNC_EPOCH_MIN || c->epoch > SYNC_EPOCH_MAX) { seterr(e, en, "epoch must be 1735689600..4102444799 (2025..2099)"); return DAEMON_ERR_BADARG; } return 0;
	case CMD_MUTE_ALARMS: if (c->mute_min > 1440) { seterr(e, en, "mute_min must be 0..1440"); return DAEMON_ERR_BADARG; } return 0;
	}
	seterr(e, en, "bad command");
	return DAEMON_ERR_BADARG;
}
int cmdq_submit(cmdq_t *q, const daemon_cmd_t *c, int64_t now, char *err, size_t en)
{
	int rc; cmdq_item_t *it; uint32_t dur;
	if (!q || !c) return DAEMON_ERR_BADARG;
	if ((rc = validate(q, c, err, en))) return rc;
	if (q->count >= CMDQ_RING) { seterr(err, en, "command queue full"); return DAEMON_ERR_FULL; }
	if (rejected(q, c, now) || pending_blocks(q, c)) { seterr(err, en, "rejected: active command from a higher source"); return DAEMON_ERR_REJECTED; }
	it = &q->ring[(q->head + q->count) % CMDQ_RING];
	it->cmd = *c;
	dur = c->duration_s ? c->duration_s : q->def_s;
	if (dur > q->max_s) dur = q->max_s;
	it->exp_utc = claims(c) ? now + (int64_t)dur : 0;
	q->count++;
	if (c->tag) { q->res[q->res_head] = (cmdq_res_t){ c->tag, DAEMON_CMD_PENDING, 0 }; q->res_head = (uint8_t)((q->res_head + 1) % CMDQ_RES); }
	return DAEMON_OK;
}
static void log_cmd(const daemon_cmd_t *c, const char *what)
{
	char t[100];
	snprintf(t, sizeof t, "%s type=%d src=%d out=%d idx=%u on=%d", what, (int)c->type, (int)c->source, (int)c->out, c->index, c->on);
	log_event(0, "CMD", t);
}
static void claim_mode(cmdq_t *q, const daemon_cmd_t *c, int64_t exp, int64_t now)
{
	if (!manual_active(q, now)) { q->mode = MODE_MANUAL; q->mode_source = c->source; q->mode_expiry_utc = exp; return; }
	if (source_rank(c->source) > source_rank(q->mode_source)) q->mode_source = c->source;
	if (exp > q->mode_expiry_utc) q->mode_expiry_utc = exp;
}
/* true = applied, false = dropped */
static bool apply_one(cmdq_t *q, const cmdq_item_t *it, int64_t now)
{
	const daemon_cmd_t *c = &it->cmd;
	if (rejected(q, c, now)) { log_cmd(c, "dropped at apply"); return false; }
	switch (c->type) {
	case CMD_SET_MODE:
		if (c->mode == MODE_MANUAL) { q->mode = MODE_MANUAL; q->mode_source = c->source; q->mode_expiry_utc = it->exp_utc; }
		else { q->mode = MODE_AUTO; q->mode_source = SRC_LOCAL_AUTO; q->mode_expiry_utc = 0; q->n_ov = 0; }
		break;
	case CMD_SET_OUTPUT: {
		int i = find_ov(q, c->out, c->index);
		if (i < 0) { if (q->n_ov >= STATE_MAX_OVERRIDES) { log_cmd(c, "override table full"); return false; } i = q->n_ov++; }
		q->ov[i] = (saved_override_t){ c->out, c->index, c->on, c->source, it->exp_utc };
		claim_mode(q, c, it->exp_utc, now);
		break; }
	case CMD_CLEAR_OUTPUT: {
		int i = find_ov(q, c->out, c->index);
		if (i >= 0) {                                /* nothing to clear = already AUTO: still applied */
			for (int k = i; k + 1 < q->n_ov; k++) q->ov[k] = q->ov[k + 1];
			q->n_ov--;
			if (q->n_ov == 0) { q->mode = MODE_AUTO; q->mode_source = SRC_LOCAL_AUTO; q->mode_expiry_utc = 0; }
		}
		break; }
	case CMD_CLEAR_OVERRIDES: q->n_ov = 0; q->mode = MODE_AUTO; q->mode_source = SRC_LOCAL_AUTO; q->mode_expiry_utc = 0; break;
	case CMD_ACK_ALARMS:
		if (c->alarm_mask == 0) { q->ack_pending = true; q->ack.all = true; }
		else if (q->ack.n < CMDQ_RING) { uint8_t b = 0; while (!((c->alarm_mask >> b) & 1u)) b++; q->ack.r[q->ack.n].bit = b; q->ack.r[q->ack.n].tag = c->tag; q->ack.n++; q->ack_pending = true; }
		if (c->mute) { q->mute_pending = true; q->mute_min = c->mute_min; } break;
	case CMD_MUTE_ALARMS: q->mute_pending = true; q->mute_min = c->mute_min; break;
	case CMD_FEED_START: case CMD_FEED_STOP: case CMD_FEED_RESET: break; /* legacy automatic commands are rejected by validate() */
	case CMD_SET_FEEDER: q->feeders.pending[c->feeder_index] = true; q->feeders.on[c->feeder_index] = c->on; q->feeders.tag[c->feeder_index] = c->tag; break;
	case CMD_GEN_START: {                                /* Fix 5g-4: test run time: default 600 s, never above the manual-command limit */
		uint32_t dur = c->duration_s ? c->duration_s : 600u;
		if (dur > q->max_s) dur = q->max_s;
		q->pwr.start = true; q->pwr.dur_s = dur; q->pwr.start_tag = c->tag; break; }
	case CMD_POWER_RESET: q->pwr.reset = true; q->pwr.reset_tag = c->tag; break;
	case CMD_SYNC_CLOCK: q->sync_pending = true; q->sync_utc = c->epoch; q->sync_tag = c->tag; break;   /* the last request wins */
	}
	log_cmd(c, "applied");
	return true;
}
static void note_result(cmdq_t *q, uint32_t tag, uint8_t st, int64_t now)
{
	if (!tag) return;
	for (int i = 0; i < CMDQ_RES; i++) if (q->res[i].tag == tag) { q->res[i].st = st; q->res[i].utc = now; return; }
}
int cmdq_result(const cmdq_t *q, uint32_t tag, int64_t *applied_utc)
{
	if (!q || !tag) return DAEMON_CMD_UNKNOWN;
	for (int i = 0; i < CMDQ_RES; i++)
		if (q->res[i].tag == tag) { if (applied_utc && q->res[i].st == DAEMON_CMD_APPLIED) *applied_utc = q->res[i].utc; return q->res[i].st; }
	return DAEMON_CMD_UNKNOWN;
}
int cmdq_apply(cmdq_t *q, int64_t now)
{
	int n = 0;
	while (q->count) {
		bool ok = apply_one(q, &q->ring[q->head], now);
		note_result(q, q->ring[q->head].cmd.tag, ok ? DAEMON_CMD_APPLIED : DAEMON_CMD_DROPPED, now);
		if (ok) { q->last_src = q->ring[q->head].cmd.source; q->last_src_set = true; }
		q->head = (uint8_t)((q->head + 1) % CMDQ_RING); q->count--; n++;
	}
	return n;
}
int cmdq_expire(cmdq_t *q, int64_t now)
{
	int k = 0, n = 0;
	for (int i = 0; i < q->n_ov; i++) { if (q->ov[i].expiry_utc > now) q->ov[k++] = q->ov[i]; else n++; }
	q->n_ov = (uint8_t)k;
	if (q->mode == MODE_MANUAL && q->mode_expiry_utc <= now) {
		q->mode = MODE_AUTO; q->mode_source = SRC_LOCAL_AUTO; q->mode_expiry_utc = 0; q->n_ov = 0; n++;
		log_event(0, "MANUAL_EXPIRED", "manual mode expired, back to AUTO");
	}
	return n;
}
bool cmdq_take_ack(cmdq_t *q) { bool a = q->ack.all; q->ack.all = false; if (!q->ack.n) q->ack_pending = false; return a; }
bool cmdq_take_ack_req(cmdq_t *q, cmdq_ack_t *a) { bool any = q->ack_pending; if (any && a) *a = q->ack; memset(&q->ack, 0, sizeof q->ack); q->ack_pending = false; return any; }
bool cmdq_take_feeders(cmdq_t *q, cmdq_feeders_t *f) { bool any = false; for (unsigned i=0;i<5;i++) if (q->feeders.pending[i]) any = true; if (any && f) *f = q->feeders; memset(&q->feeders, 0, sizeof q->feeders); return any; }
bool cmdq_take_power(cmdq_t *q, cmdq_power_t *p) { bool any = q->pwr.start || q->pwr.reset; if (any && p) *p = q->pwr; memset(&q->pwr, 0, sizeof q->pwr); return any; }
bool cmdq_take_sync(cmdq_t *q, int64_t *epoch, uint32_t *tag) { bool s = q->sync_pending; if (s) { if (epoch) *epoch = q->sync_utc; if (tag) *tag = q->sync_tag; } q->sync_pending = false; return s; }
void cmdq_fail_tag(cmdq_t *q, uint32_t tag, int64_t now) { note_result(q, tag, DAEMON_CMD_DROPPED, now); }
bool cmdq_take_mute(cmdq_t *q, uint32_t *mute_min) { bool m = q->mute_pending; if (m && mute_min) *mute_min = q->mute_min; q->mute_pending = false; return m; }
static void add_mask(cmdq_mask_t *m, int *n, int max, out_kind_t o, uint8_t idx, const char *r)
{
	if (*n < max) { m[*n].out = o; m[*n].index = idx; m[*n].reason = r; (*n)++; }
}
static bool *slot(core_outputs_t *o, out_kind_t k, uint8_t idx)
{
	switch (k) {
	case OUT_FAN: return &o->fan[idx];
	case OUT_PAD: return &o->pad_pump;
	case OUT_HEATER: return &o->heater;
	default: return &o->light;
	}
}
int cmdq_resolve(const cmdq_t *q, core_outputs_t *out, const cmdq_safety_t *sf, cmdq_mask_t *m, int max)
{
	int n = 0;
	if (q->mode == MODE_MANUAL)
		for (int i = 0; i < q->n_ov; i++) {
			const saved_override_t *o = &q->ov[i];
			if (o->out == OUT_FAN && o->index >= CORE_MAX_FANS) continue;
			*slot(out, o->out, o->index) = o->on;
			if (!o->on) { if (o->out == OUT_FAN && sf->crit_heat) add_mask(m, &n, max, o->out, o->index, "critical_heat"); continue; }
			if (o->out == OUT_PAD && sf->sump_low) add_mask(m, &n, max, o->out, 0, "sump_low");
			if (o->out == OUT_HEATER && sf->heater_fault) add_mask(m, &n, max, o->out, 0, "heater_hw_fault");
			else if (o->out == OUT_HEATER && sf->crit_heat) add_mask(m, &n, max, o->out, 0, "critical_heat");
		}
	if (sf->crit_heat) { for (int i = 0; i < q->fan_count && i < CORE_MAX_FANS; i++) out->fan[i] = true; out->heater = false; }
	if (sf->sump_low) out->pad_pump = false;
	if (sf->heater_fault) out->heater = false;
	return n;
}
void cmdq_export(const cmdq_t *q, persist_state_t *p)
{
	p->mode = q->mode; p->mode_source = q->mode_source; p->mode_expiry_utc = q->mode_expiry_utc;
	memset(p->ov, 0, sizeof p->ov);
	memcpy(p->ov, q->ov, sizeof(saved_override_t) * q->n_ov);
	p->n_ov = q->n_ov;
}
void cmdq_import(cmdq_t *q, const persist_state_t *p, int64_t now)
{
	persist_state_t t = *p;
	state_prune_expired(&t, now);
	q->mode = t.mode; q->mode_source = t.mode_source; q->mode_expiry_utc = t.mode_expiry_utc;
	q->n_ov = t.n_ov > STATE_MAX_OVERRIDES ? STATE_MAX_OVERRIDES : t.n_ov;
	memcpy(q->ov, t.ov, sizeof(saved_override_t) * q->n_ov);
	if (q->mode == MODE_AUTO) q->n_ov = 0;
	cmdq_set_limits(q, q->def_s, q->max_s, q->fan_count);
}

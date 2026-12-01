/* alarms.c -- see alarms.h. C11, no globals, no I/O. */
#include "alarms.h"
#include <string.h>

static void emit(alarm_out_t *o, alarm_event_type_t t, uint8_t ch, alarm_level_t lv)
{
    if (o->n_events < ALARM_MAX_EVENTS) {
        o->ev[o->n_events].type    = t;
        o->ev[o->n_events].channel = ch;
        o->ev[o->n_events].level   = lv;
        o->n_events++;
    } else {
        o->events_dropped = true;
    }
}

void alarms_init(alarm_state_t *st)
{
    memset(st, 0, sizeof *st);
}

bool alarms_cfg_valid(const alarm_cfg_t *cfg)
{
    if (cfg->n > ALARM_MAX_CHANNELS) return false;
    for (uint8_t i = 0; i < cfg->n; i++) {
        const alarm_chan_cfg_t *c = &cfg->ch[i];
        if (!c->enabled) continue;
        if (c->kind == ALARM_KIND_HIGH && c->clear > c->trip) return false;
        if (c->kind == ALARM_KIND_LOW  && c->clear < c->trip) return false;
    }
    return true;
}

/* Is the alarm condition true? 'in_alarm' selects the hysteresis threshold. */
static bool cond_eval(const alarm_chan_cfg_t *c, const alarm_sample_t *s, bool in_alarm)
{
    if (!s->valid)
        return c->fault_on_invalid ? true : in_alarm;   /* hold last decision */

    switch (c->kind) {
    case ALARM_KIND_DIGITAL: return s->value > 0.5f;
    case ALARM_KIND_HIGH:    return in_alarm ? (s->value >  c->clear) : (s->value >= c->trip);
    case ALARM_KIND_LOW:     return in_alarm ? (s->value <  c->clear) : (s->value <= c->trip);
    }
    return false;
}

/* Is any other member of the same dedup group ACTIVE? all_acked reports their ack state. */
static bool group_active(const alarm_cfg_t *cfg, const alarm_state_t *st,
                         uint8_t n, uint8_t self, uint8_t grp, bool *all_acked)
{
    bool found = false;
    *all_acked = true;
    if (grp == 0) return false;
    for (uint8_t j = 0; j < n; j++) {
        if (j == self) continue;
        if (!cfg->ch[j].enabled || cfg->ch[j].dedup_group != grp) continue;
        if (st->ch[j].phase == ALARM_PH_ACTIVE) {
            found = true;
            if (!st->ch[j].acked) *all_acked = false;
        }
    }
    return found;
}

void alarms_tick(const alarm_cfg_t *cfg, alarm_state_t *st,
                 const alarm_in_t *in, alarm_out_t *out)
{
    memset(out, 0, sizeof *out);
    const ms_t now = in->now_ms;
    const uint8_t n = (cfg->n > ALARM_MAX_CHANNELS) ? ALARM_MAX_CHANNELS : cfg->n;

    if (!st->init) {
        alarms_init(st);
        st->init = true;
        st->prev_ack  = in->ack_cmd;    /* a command held at boot is not an edge */
        st->prev_mute = in->mute_cmd;
    }
    const bool ack_edge  = in->ack_cmd  && !st->prev_ack;
    const bool mute_edge = in->mute_cmd && !st->prev_mute;
    st->prev_ack  = in->ack_cmd;
    st->prev_mute = in->mute_cmd;

    /* 1. Acknowledge: acts on alarms that existed BEFORE this tick. */
    if (ack_edge || in->ack_mask) {
        for (uint8_t i = 0; i < n; i++) {
            alarm_chan_state_t *cs = &st->ch[i];
            if (!ack_edge && !((in->ack_mask >> i) & 1u)) continue;   /* Fix 5g-5: per-channel ack */
            if (cs->phase == ALARM_PH_ACTIVE && !cs->acked) {
                cs->acked = true;
                emit(out, ALARM_EV_ACKED, i, cfg->ch[i].level);
            } else if (cs->phase == ALARM_PH_RTN) {
                cs->phase = ALARM_PH_IDLE;
                cs->acked = false;
                emit(out, ALARM_EV_CLEARED, i, cfg->ch[i].level);
            }
        }
    }

    /* 2. Mute: only meaningful if something is unacked and active. */
    if (mute_edge) {
        for (uint8_t i = 0; i < n; i++) {
            if (st->ch[i].phase == ALARM_PH_ACTIVE && !st->ch[i].acked) {
                st->muted = true;
                st->mute_since = now;
                break;
            }
        }
    }

    /* 3. Channel state machines. */
    bool new_raise = false;
    for (uint8_t i = 0; i < n; i++) {
        const alarm_chan_cfg_t *c = &cfg->ch[i];
        alarm_chan_state_t *cs = &st->ch[i];

        if (!c->enabled) {
            if (cs->phase != ALARM_PH_IDLE) memset(cs, 0, sizeof *cs);
            continue;
        }

        const bool in_alarm = (cs->phase == ALARM_PH_PENDING || cs->phase == ALARM_PH_ACTIVE);
        const bool cond = cond_eval(c, &in->s[i], in_alarm);

        if (cs->phase == ALARM_PH_IDLE && cond) {
            cs->phase = ALARM_PH_PENDING;
            cs->t_ref = now;
        }

        if (cs->phase == ALARM_PH_PENDING) {
            if (!cond) {
                cs->phase = ALARM_PH_IDLE;          /* glitch shorter than delay_on */
            } else if (ms_reached(now, cs->t_ref, c->delay_on_ms)) {
                bool grp_acked;
                const bool grp = group_active(cfg, st, n, i, c->dedup_group, &grp_acked);
                cs->phase = ALARM_PH_ACTIVE;
                cs->clearing = false;
                cs->occurrences++;
                if (grp) {                          /* de-duplicated: silent join */
                    cs->acked = grp_acked;
                } else {
                    cs->acked = false;
                    emit(out, ALARM_EV_RAISED, i, c->level);
                    new_raise = true;
                }
            }
        } else if (cs->phase == ALARM_PH_ACTIVE) {
            if (cond) {
                cs->clearing = false;
            } else {
                if (!cs->clearing) { cs->clearing = true; cs->t_clear = now; }
                if (ms_reached(now, cs->t_clear, c->delay_off_ms)) {
                    cs->clearing = false;
                    if (c->latching && !cs->acked) {
                        cs->phase = ALARM_PH_RTN;
                        emit(out, ALARM_EV_RETURNED, i, c->level);
                    } else {
                        cs->phase = ALARM_PH_IDLE;
                        cs->acked = false;
                        emit(out, ALARM_EV_CLEARED, i, c->level);
                    }
                }
            }
        } else if (cs->phase == ALARM_PH_RTN) {
            if (cond) {                              /* re-tripped before ack */
                cs->phase = ALARM_PH_ACTIVE;
                cs->clearing = false;
            }
        }
    }
    if (new_raise) st->muted = false;

    /* 4. Aggregates. */
    bool crit_unacked = false, warn_unacked = false, relay = false;
    for (uint8_t i = 0; i < n; i++) {
        const alarm_chan_state_t *cs = &st->ch[i];
        const alarm_level_t lv = cfg->ch[i].level;
        if (cs->phase == ALARM_PH_ACTIVE) {
            out->active_mask |= (uint16_t)(1u << i);
            out->n_active++;
            if (lv == LEVEL_CRITICAL) out->n_crit_active++; else out->n_warn_active++;
            if (!cs->acked) {
                out->unacked_mask |= (uint16_t)(1u << i);
                if (lv == LEVEL_CRITICAL) crit_unacked = true; else warn_unacked = true;
            }
        } else if (cs->phase == ALARM_PH_RTN) {
            out->rtn_mask     |= (uint16_t)(1u << i);
            out->unacked_mask |= (uint16_t)(1u << i);
        }
        if (cs->phase == ALARM_PH_ACTIVE || cs->phase == ALARM_PH_RTN) {
            if (lv == LEVEL_CRITICAL || cfg->relay_on_warning) relay = true;
        }
    }
    out->any_unacked = (out->unacked_mask != 0);
    out->relay = relay;

    /* 5. Mute housekeeping. */
    if (!crit_unacked && !warn_unacked) {
        st->muted = false;                     /* nothing left to be muted */
    } else if (st->muted && cfg->mute_timeout_ms != 0 && crit_unacked &&
               ms_reached(now, st->mute_since, cfg->mute_timeout_ms)) {
        st->muted = false;                     /* re-sound for unacked CRITICAL */
    }
    out->muted = st->muted;

    /* 6. Buzzer. */
    uint8_t mode = 0;
    if (!st->muted) mode = crit_unacked ? 2 : (warn_unacked ? 1 : 0);
    if (mode != st->buz_mode) { st->buz_mode = mode; st->buz_t0 = now; }

    if (mode != 0) {
        const uint32_t on  = (mode == 2) ? cfg->crit_on_ms  : cfg->warn_on_ms;
        const uint32_t off = (mode == 2) ? cfg->crit_off_ms : cfg->warn_off_ms;
        if (off == 0 || on == 0) {
            out->buzzer = (on != 0 || off == 0);   /* steady tone */
        } else {
            out->buzzer = (ms_elapsed(now, st->buz_t0) % (on + off)) < on;
        }
    }
}

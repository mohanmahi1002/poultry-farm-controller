/* feed.c -- see feed.h. C11, no globals, no I/O. */
#include "feed.h"
#include <string.h>

#define HOUR_MS 3600000u

void feed_init(feed_node_state_t *st)
{
    memset(st, 0, sizeof *st);
    st->state = FEED_IDLE;
}

bool feed_in_window(const feed_cfg_t *cfg, uint16_t m)
{
    if (cfg->n_windows == 0) return true;
    const uint8_t n = (cfg->n_windows > FEED_MAX_WINDOWS) ? FEED_MAX_WINDOWS : cfg->n_windows;
    for (uint8_t i = 0; i < n; i++) {
        const uint16_t s = cfg->win[i].start_min, e = cfg->win[i].end_min;
        if (s == e) continue;                                  /* empty window */
        if (s < e) { if (m >= s && m < e) return true; }
        else       { if (m >= s || m < e) return true; }       /* wraps midnight */
    }
    return false;
}

static void set_motors(feed_node_state_t *st, ms_t now, bool m1, bool m4)
{
    if (m1 && !st->m1) st->m1_on_since = now;
    if (!m1 && st->m1) st->m1_off_since = now;
    if (m4 && !st->m4) st->m4_on_since = now;
    if (!m4 && st->m4) st->m4_off_since = now;
    st->m1 = m1;
    st->m4 = m4;
}

static void to_state(feed_node_state_t *st, feed_state_t s, ms_t now)
{
    st->state = s;
    st->state_since = now;
}

static uint8_t starts_in_last_hour(const feed_node_state_t *st, ms_t now)
{
    uint8_t c = 0;
    for (uint8_t i = 0; i < st->start_n; i++)
        if (ms_elapsed(now, st->start_ts[i]) < HOUR_MS) c++;
    return c;
}

static bool start_gate_ok(const feed_cfg_t *cfg, const feed_node_state_t *st, ms_t now)
{
    if (!ms_reached(now, st->m1_off_since, cfg->min_off_ms)) return false;
    if (!ms_reached(now, st->m4_off_since, cfg->min_off_ms)) return false;
    if (cfg->max_starts_per_hour != 0) {
        uint8_t lim = cfg->max_starts_per_hour;
        if (lim > FEED_MAX_STARTS) lim = FEED_MAX_STARTS;
        if (starts_in_last_hour(st, now) >= lim) return false;
    }
    return true;
}

static void record_start(feed_node_state_t *st, ms_t now)
{
    st->start_ts[st->start_head] = now;
    st->start_head = (uint8_t)((st->start_head + 1u) % FEED_MAX_STARTS);
    if (st->start_n < FEED_MAX_STARTS) st->start_n++;
}

/* A failed cycle: motors off at once, one retry, then latch ALARM. */
static void fail_cycle(feed_node_state_t *st, ms_t now)
{
    set_motors(st, now, false, false);
    st->fails++;
    to_state(st, st->fails >= 2 ? FEED_ALARM : FEED_RETRY_WAIT, now);
}

/* Begin a cycle (also used by the retry). Honours motor-fault inhibit. */
static void try_start(feed_node_state_t *st, const feed_in_t *in, ms_t now)
{
    if (in->m1_fault || in->m4_fault) { fail_cycle(st, now); return; }
    record_start(st, now);
    st->cycle_start = now;
    st->stop_reason = STOP_NONE;
    set_motors(st, now, false, true);            /* downstream first */
    to_state(st, FEED_START_M4, now);
}

void feed_tick(const feed_cfg_t *cfg, feed_node_state_t *st,
               const feed_in_t *in, feed_out_t *out)
{
    const ms_t now = in->now_ms;
    memset(out, 0, sizeof *out);

    if (!st->init) {
        feed_init(st);
        st->init = true;
        st->state_since = now;
        st->m1_off_since = st->m4_off_since = now;   /* no start right after boot */
        st->pan_prev = in->pan_full; st->pan_edge = now;
        st->prev_reset = in->reset_cmd;
    }
    const bool reset = in->reset_cmd && !st->prev_reset;
    st->prev_reset = in->reset_cmd;

    /* ---- sensor self-checks ---------------------------------------------- */
    uint8_t sf = 0;
    const bool hopper_bad = !in->hopper_valid || (in->hopper_high && in->hopper_low);
    if (hopper_bad)       sf |= FEED_SF_HOPPER;
    if (!in->pan_valid)   sf |= FEED_SF_PAN;
    const bool temp_bad = !in->temp_valid || in->temp_c < -40.0f || in->temp_c > 90.0f;
    if (temp_bad)         sf |= FEED_SF_TEMP;
    const bool time_bad = !in->time_valid || in->minute_of_day >= 1440u;
    if (time_bad)         sf |= FEED_SF_TIME;

    if (in->pan_full != st->pan_prev) { st->pan_prev = in->pan_full; st->pan_edge = now; }
    if (cfg->pan_stuck_ms != 0 && in->pan_valid && in->pan_full &&
        ms_reached(now, st->pan_edge, cfg->pan_stuck_ms))
        sf |= FEED_SF_PAN_STUCK;                 /* flag only, does not block */

    /* ---- blocks ------------------------------------------------------------ */
    if (cfg->heat_enabled && !temp_bad) {
        if (!st->heat_blocked && in->temp_c >= cfg->heat_block_c) st->heat_blocked = true;
        else if (st->heat_blocked && in->temp_c <= cfg->heat_block_c - cfg->heat_hyst_c)
            st->heat_blocked = false;
    }
    uint8_t blk = 0;
    if (in->gen_active)                                   blk |= FEED_BLK_GEN;
    if (cfg->heat_enabled && (st->heat_blocked || (temp_bad && cfg->temp_invalid_blocks)))
                                                          blk |= FEED_BLK_HEAT;
    if (hopper_bad || !in->pan_valid)                     blk |= FEED_BLK_SENSOR;
    if (time_bad && !cfg->allow_without_time)             blk |= FEED_BLK_TIME;
    if (in->hold)                                         blk |= FEED_BLK_MANUAL;

    const bool in_window = time_bad ? cfg->allow_without_time
                                    : feed_in_window(cfg, in->minute_of_day);

    /* ---- emergency: blocks stop a running cycle immediately ---------------- */
    const bool moving = (st->state == FEED_START_M4 || st->state == FEED_RUN ||
                         st->state == FEED_RUNON);
    if (moving && blk != 0) {
        set_motors(st, now, false, false);         /* M1 then M4, same tick */
        to_state(st, FEED_IDLE, now);
    }

    /* ---- failure detection while a cycle is in progress -------------------- */
    if (st->state == FEED_START_M4 || st->state == FEED_RUN || st->state == FEED_RUNON) {
        bool failed = false;
        if ((st->m1 && in->m1_fault) || (st->m4 && in->m4_fault)) failed = true;
        if (cfg->use_run_fb) {
            if (st->m1 && !in->m1_run_fb && ms_reached(now, st->m1_on_since, cfg->run_fb_confirm_ms)) failed = true;
            if (st->m4 && !in->m4_run_fb && ms_reached(now, st->m4_on_since, cfg->run_fb_confirm_ms)) failed = true;
        }
        if (st->state != FEED_RUNON && cfg->max_run_ms != 0 &&
            ms_reached(now, st->cycle_start, cfg->max_run_ms))
            failed = true;                          /* ran too long, never reached a stop condition */
        if (failed) fail_cycle(st, now);
    }

    /* ---- state machine ------------------------------------------------------ */
    switch (st->state) {

    case FEED_IDLE:
        if (in_window && blk == 0 && (in->hopper_low || in->start_req) && !in->pan_full && start_gate_ok(cfg, st, now))
            try_start(st, in, now);
        break;

    case FEED_START_M4:
    case FEED_RUN: {
        feed_stop_t r = STOP_NONE;
        if (in->hopper_high)  r = STOP_HOPPER;
        else if (in->pan_full) r = STOP_PAN;
        else if (in->schedule_end || !in_window) r = STOP_WINDOW;

        if (r != STOP_NONE) {
            set_motors(st, now, false, true);       /* upstream stops FIRST, M4 runs on */
            st->stop_reason = r;
            to_state(st, FEED_RUNON, now);
        } else if (st->state == FEED_START_M4 &&
                   ms_reached(now, st->state_since, cfg->downstream_lead_ms)) {
            set_motors(st, now, true, true);
            to_state(st, FEED_RUN, now);
        }
        break;
    }

    case FEED_RUNON: {
        const uint32_t d = (st->stop_reason == STOP_PAN) ? cfg->pan_full_run_on_ms : cfg->run_on_ms;
        if (ms_reached(now, st->state_since, d)) {
            set_motors(st, now, false, false);
            if (st->stop_reason == STOP_HOPPER || st->stop_reason == STOP_PAN) st->fails = 0;
            to_state(st, FEED_IDLE, now);
        }
        break;
    }

    case FEED_RETRY_WAIT:
        if (!in_window || in->hopper_high || in->pan_full) {
            st->fails = 0;                          /* no longer needed */
            to_state(st, FEED_IDLE, now);
        } else if (blk == 0 && ms_reached(now, st->state_since, cfg->retry_pause_ms) &&
                   start_gate_ok(cfg, st, now)) {
            try_start(st, in, now);
        }
        break;

    case FEED_ALARM:
        set_motors(st, now, false, false);
        if (reset) { st->fails = 0; to_state(st, FEED_IDLE, now); }
        break;
    }

    out->m1 = st->m1;
    out->m4 = st->m4;
    out->state = st->state;
    out->alarm_feed_fail = (st->state == FEED_ALARM);
    out->sensor_fault = sf;
    out->blocks = blk;
    out->in_window = in_window;
    out->starts_last_hour = starts_in_last_hour(st, now);
}

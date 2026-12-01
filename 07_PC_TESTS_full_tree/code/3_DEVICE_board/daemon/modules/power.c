/* power.c -- see power.h. C11, no globals, no I/O. */
#include "power.h"
#include <string.h>

void power_init(power_state_t *st)
{
    memset(st, 0, sizeof *st);
    st->state   = ATS_GRID;
    st->hold_eb = true;
}

static void enter(power_state_t *st, ats_state_t s, ms_t now)
{
    st->state = s;
    st->state_since = now;
}

static void fail_to(power_state_t *st, ats_fault_t f, ms_t now)
{
    st->fault = f;
    enter(st, ATS_FAULT, now);
}

static void begin_attempt(power_state_t *st, ms_t now)
{
    st->attempt++;
    enter(st, ATS_GEN_START, now);
}

/* ---- confirmation helpers (use granted command state, not the request) --- */

static bool eb_closed_conf(const power_cfg_t *c, const power_state_t *st,
                           const power_in_t *in, ms_t now)
{
    if (c->use_feedback) return in->eb_fb_closed;
    return st->eb_cmd && ms_reached(now, st->eb_cmd_since, c->contactor_travel_ms);
}
static bool eb_open_conf(const power_cfg_t *c, const power_state_t *st,
                         const power_in_t *in, ms_t now)
{
    if (c->use_feedback) return !in->eb_fb_closed;
    return !st->eb_cmd && ms_reached(now, st->eb_cmd_since, c->contactor_travel_ms);
}
static bool gen_closed_conf(const power_cfg_t *c, const power_state_t *st,
                            const power_in_t *in, ms_t now)
{
    if (c->use_feedback) return in->gen_fb_closed;
    return st->gen_cmd && ms_reached(now, st->gen_cmd_since, c->contactor_travel_ms);
}
static bool gen_open_conf(const power_cfg_t *c, const power_state_t *st,
                          const power_in_t *in, ms_t now)
{
    if (c->use_feedback) return !in->gen_fb_closed;
    return !st->gen_cmd && ms_reached(now, st->gen_cmd_since, c->contactor_travel_ms);
}

/* ---- software interlock -------------------------------------------------- */

bool power_interlock_filter(const power_cfg_t *cfg, const power_state_t *st,
                            const power_in_t *in, bool want_eb, bool want_gen,
                            bool *grant_eb, bool *grant_gen)
{
    const ms_t now = in->now_ms;
    *grant_eb = false;
    *grant_gen = false;

    if (want_eb && want_gen) return true;               /* conflict: grant none */

    if (want_eb) {
        const bool gen_dead = !st->gen_cmd && ms_reached(now, st->gen_cmd_since, cfg->bbm_ms);
        const bool gen_fb_open = !cfg->use_feedback || !in->gen_fb_closed;
        *grant_eb = gen_dead && gen_fb_open;
    }
    if (want_gen) {
        const bool eb_dead = !st->eb_cmd && ms_reached(now, st->eb_cmd_since, cfg->bbm_ms);
        const bool eb_fb_open = !cfg->use_feedback || !in->eb_fb_closed;
        *grant_gen = eb_dead && eb_fb_open;
    }
    return false;
}

/* ---- main tick ------------------------------------------------------------ */

void power_tick(const power_cfg_t *cfg, power_state_t *st,
                const power_in_t *in, power_out_t *out)
{
    const ms_t now = in->now_ms;
    memset(out, 0, sizeof *out);

    if (!st->init) {
        power_init(st);
        st->init = true;
        st->eb_cmd_since = st->gen_cmd_since = now;     /* boot counts as "just opened" */
        st->state_since = now;
        st->grid_prev = in->grid_ok; st->grid_edge = now;
        st->gen_prev  = in->gen_ok;  st->gen_edge  = now;
        st->prev_reset = in->reset_cmd;
    }

    if (in->grid_ok != st->grid_prev) { st->grid_prev = in->grid_ok; st->grid_edge = now; }
    if (in->gen_ok  != st->gen_prev)  { st->gen_prev  = in->gen_ok;  st->gen_edge  = now; }
    const bool reset = in->reset_cmd && !st->prev_reset;
    st->prev_reset = in->reset_cmd;

    const bool grid_good = in->grid_ok && ms_reached(now, st->grid_edge, cfg->grid_return_debounce_ms);
    const bool grid_bad  = !in->grid_ok && ms_reached(now, st->grid_edge, cfg->grid_fail_debounce_ms);
    const bool gen_stable = in->gen_ok && ms_reached(now, st->gen_edge, cfg->gen_stabilise_ms);
    const bool gen_lost   = !in->gen_ok && ms_reached(now, st->gen_edge, cfg->gen_loss_debounce_ms);

    bool want_eb = false, want_gen = false, want_start = false;

    /* Both contactors reading closed = physical paralleling. Never continue. */
    if (cfg->use_feedback && in->eb_fb_closed && in->gen_fb_closed && st->state != ATS_FAULT) {
        fail_to(st, ATS_FAULT_INTERLOCK, now);
    }

    switch (st->state) {

    case ATS_GRID:
        want_eb = true;
        want_start = in->manual_start;                     /* Fix 5g-4: test run, contactors untouched */
        if (!in->grid_ok) enter(st, ATS_GRID_FAIL_DEBOUNCE, now);
        break;

    case ATS_GRID_FAIL_DEBOUNCE:
        want_eb = true;
        want_start = in->manual_start;
        if (in->grid_ok) {
            enter(st, ATS_GRID, now);
        } else if (grid_bad && ms_reached(now, st->state_since, cfg->grid_fail_debounce_ms)) {
            st->attempt = 0;
            st->hold_eb = true;
            begin_attempt(st, now);
        }
        break;

    case ATS_GEN_START:
        want_eb = st->hold_eb;
        want_start = true;
        if (grid_good) {                                   /* grid back: abort */
            enter(st, ATS_GRID, now);
        } else if (in->gen_ok) {
            enter(st, ATS_GEN_STABILISE, now);
        } else if (ms_reached(now, st->state_since, cfg->gen_start_timeout_ms)) {
            want_start = false;
            if (st->attempt >= cfg->gen_max_attempts) enter(st, ATS_GEN_LOCKOUT, now);
            else enter(st, ATS_GEN_RETRY_WAIT, now);
        }
        break;

    case ATS_GEN_RETRY_WAIT:
        want_eb = st->hold_eb;
        if (grid_good) {
            enter(st, ATS_GRID, now);
        } else if (ms_reached(now, st->state_since, cfg->gen_retry_pause_ms)) {
            begin_attempt(st, now);
        }
        break;

    case ATS_GEN_STABILISE:
        want_eb = st->hold_eb;
        want_start = true;
        if (grid_good) {
            enter(st, ATS_GRID, now);                      /* unloaded: stop at once */
        } else if (!in->gen_ok) {                          /* lost before stable: failed attempt */
            want_start = false;
            if (st->attempt >= cfg->gen_max_attempts) enter(st, ATS_GEN_LOCKOUT, now);
            else enter(st, ATS_GEN_RETRY_WAIT, now);
        } else if (gen_stable && ms_reached(now, st->state_since, cfg->gen_stabilise_ms)) {
            enter(st, ATS_OPEN_EB, now);
        }
        break;

    case ATS_OPEN_EB:
        want_start = true;                                 /* EB output OFF */
        if (eb_open_conf(cfg, st, in, now)) {
            st->target = 1;
            enter(st, ATS_BREAK, now);
        } else if (ms_reached(now, st->state_since, cfg->contactor_timeout_ms)) {
            fail_to(st, ATS_FAULT_EB_OPEN, now);
        }
        break;

    case ATS_OPEN_GEN:
        want_start = true;                                 /* GEN output OFF */
        if (gen_open_conf(cfg, st, in, now)) {
            enter(st, ATS_BREAK, now);                     /* st->target set by caller */
        } else if (ms_reached(now, st->state_since, cfg->contactor_timeout_ms)) {
            fail_to(st, ATS_FAULT_GEN_OPEN, now);
        }
        break;

    case ATS_BREAK: {
        want_start = true;                                 /* both outputs OFF */
        const bool eb_open  = eb_open_conf(cfg, st, in, now);
        const bool gen_open = gen_open_conf(cfg, st, in, now);
        if (eb_open && gen_open && ms_reached(now, st->state_since, cfg->bbm_ms)) {
            /* re-evaluate what is actually available now */
            if (st->target == 1 ? grid_good : in->grid_ok) {
                enter(st, ATS_CLOSE_EB, now);
            } else if (in->gen_ok) {
                enter(st, ATS_CLOSE_GEN, now);
            } else {
                st->attempt = 0;
                st->hold_eb = false;
                begin_attempt(st, now);
            }
        } else if (ms_reached(now, st->state_since, cfg->contactor_timeout_ms + cfg->bbm_ms)) {
            fail_to(st, eb_open ? ATS_FAULT_GEN_OPEN : ATS_FAULT_EB_OPEN, now);
        }
        break;
    }

    case ATS_CLOSE_GEN:
        want_gen = true;
        want_start = true;
        if (gen_closed_conf(cfg, st, in, now)) {
            enter(st, ATS_ON_GEN, now);
        } else if (ms_reached(now, st->state_since, cfg->contactor_timeout_ms)) {
            fail_to(st, ATS_FAULT_GEN_CLOSE, now);
        }
        break;

    case ATS_CLOSE_EB:
        want_eb = true;
        want_start = true;                                 /* gen keeps running for cooldown */
        if (eb_closed_conf(cfg, st, in, now)) {
            enter(st, ATS_COOLDOWN, now);
        } else if (ms_reached(now, st->state_since, cfg->contactor_timeout_ms)) {
            fail_to(st, ATS_FAULT_EB_CLOSE, now);
        }
        break;

    case ATS_ON_GEN:
        want_gen = true;
        want_start = true;
        if (gen_lost) {
            st->target = 1;
            enter(st, ATS_OPEN_GEN, now);
        } else if (in->grid_ok) {
            enter(st, ATS_GRID_RETURN_DEBOUNCE, now);
        }
        break;

    case ATS_GRID_RETURN_DEBOUNCE:
        want_gen = true;
        want_start = true;
        if (gen_lost) {
            st->target = 1;
            enter(st, ATS_OPEN_GEN, now);
        } else if (!in->grid_ok) {
            enter(st, ATS_ON_GEN, now);
        } else if (grid_good) {
            st->target = 0;
            enter(st, ATS_OPEN_GEN, now);
        }
        break;

    case ATS_COOLDOWN:
        want_eb = true;
        want_start = true;
        if (grid_bad) {                                    /* grid failed again, gen still running */
            st->attempt = 0;
            st->hold_eb = true;
            begin_attempt(st, now);
        } else if (ms_reached(now, st->state_since, cfg->gen_cooldown_ms)) {
            enter(st, ATS_GRID, now);                      /* start request drops */
        }
        break;

    case ATS_GEN_LOCKOUT:
        want_eb = st->hold_eb;                             /* grid side was never opened */
        if (grid_good) {
            enter(st, ATS_GRID, now);
        } else if (reset || (cfg->lockout_auto_retry_ms != 0 &&
                   ms_reached(now, st->state_since, cfg->lockout_auto_retry_ms))) {
            st->attempt = 0;
            begin_attempt(st, now);
        }
        break;

    case ATS_FAULT:
        /* all outputs OFF until reset */
        if (reset) {
            st->fault = ATS_FAULT_NONE;
            st->hold_eb = false;
            st->target = in->grid_ok ? 0 : 1;
            enter(st, ATS_BREAK, now);
        }
        break;
    }

    /* ---- final stage: software interlock on the outputs ------------------- */
    bool grant_eb, grant_gen;
    const bool conflict = power_interlock_filter(cfg, st, in, want_eb, want_gen,
                                                 &grant_eb, &grant_gen);
    if (conflict) {
        out->interlock_trip = true;
        want_start = false;
        if (st->state != ATS_FAULT) fail_to(st, ATS_FAULT_INTERLOCK, now);
    }
    out->interlock_denied = (want_eb && !grant_eb) || (want_gen && !grant_gen);

    if (grant_eb  != st->eb_cmd)  { st->eb_cmd  = grant_eb;  st->eb_cmd_since  = now; }
    if (grant_gen != st->gen_cmd) { st->gen_cmd = grant_gen; st->gen_cmd_since = now; }
    st->gen_start_cmd = want_start;

    /* ---- supply tracking + staggered load restart -------------------------- */
    uint8_t src = 0;
    if (eb_closed_conf(cfg, st, in, now) && in->grid_ok && !st->gen_cmd)       src = 1;
    else if (gen_closed_conf(cfg, st, in, now) && in->gen_ok && !st->eb_cmd)   src = 2;
    if (src != st->supply_src) { st->supply_src = src; st->supply_since = now; }

    uint8_t mask = 0;
    if (src != 0) {
        const uint32_t el = ms_elapsed(now, st->supply_since);
        const uint8_t nl = (cfg->n_loads > POWER_MAX_LOADS) ? POWER_MAX_LOADS : cfg->n_loads;
        for (uint8_t i = 0; i < nl; i++) {
            if (src == 2 && !((cfg->gen_load_mask >> i) & 1u)) continue;
            if (el >= cfg->load_settle_ms + (uint32_t)i * cfg->load_stagger_ms)
                mask |= (uint8_t)(1u << i);
        }
    }

    out->gen_start = st->gen_start_cmd;
    out->eb_close  = st->eb_cmd;
    out->gen_close = st->gen_cmd;
    out->load_mask = mask;
    out->state     = st->state;
    out->fault     = st->fault;
    out->on_grid   = (src == 1);
    out->on_gen    = (src == 2);
    out->alarm_gen_start_fail = (st->state == ATS_GEN_LOCKOUT);
    out->alarm_fault          = (st->state == ATS_FAULT);
}

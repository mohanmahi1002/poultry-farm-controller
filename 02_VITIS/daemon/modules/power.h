/*
 * power.h -- ATS (grid / generator) state machine, pure tick style.
 *
 * Sequence (grid -> generator):
 *   GRID -> GRID_FAIL_DEBOUNCE -> GEN_START (retries, timeout per attempt)
 *        -> GEN_STABILISE -> OPEN_EB -> BREAK (break-before-make delay)
 *        -> CLOSE_GEN -> ON_GEN
 * Return (generator -> grid):
 *   ON_GEN -> GRID_RETURN_DEBOUNCE -> OPEN_GEN -> BREAK -> CLOSE_EB
 *          -> COOLDOWN (gen runs unloaded, then stops) -> GRID
 * Failure states:
 *   GEN_LOCKOUT : all start attempts failed. EB was never opened, so the
 *                 grid side stays connected; alarm until grid returns or reset.
 *   FAULT       : a contactor failed to open/close, or an interlock violation
 *                 was seen. Both contactor outputs OFF, latched until reset.
 *
 * "EB" = grid (Eskom/Electricity Board) contactor, "GEN" = generator contactor.
 *
 * ---------------------------------------------------------------------------
 * INTERLOCK -- READ THIS
 * ---------------------------------------------------------------------------
 * 1. SOFTWARE interlock (this file): independently of the state machine, the
 *    final outputs pass through power_interlock_filter(), which
 *      - never grants EB and GEN at the same time,
 *      - grants a close only if the OTHER output has been OFF for >= bbm_ms
 *        and (if feedback is used) the other contactor's aux reads open,
 *      - after boot behaves as if both were just switched off (bbm_ms wait).
 *    If both feedbacks ever read closed, outputs go OFF and the module enters
 *    FAULT (ATS_FAULT_INTERLOCK).
 * 2. HARDWARE interlock is MANDATORY and is NOT replaced by this software:
 *    use mechanically interlocked contactors / a purpose-built changeover
 *    switch, and/or wire each contactor coil through the other's NC auxiliary
 *    contact. Software can hang, be mis-flashed, or lose its I/O; a
 *    paralleled grid and generator can destroy equipment and kill people.
 *    This module is a convenience and diagnostic layer, not a safety function.
 *
 * Staggered load restart: whenever a source is confirmed closed AND healthy,
 * load i is enabled at load_settle_ms + i*load_stagger_ms after that moment
 * (lowest index first). Any loss of supply or source change drops all loads
 * at once. On generator only loads in gen_load_mask are allowed.
 *
 * Notes: after a boot the first close is delayed by bbm_ms (safe default).
 * grid_ok / gen_ok are assumed already filtered voltage/frequency-OK flags.
 */
#ifndef POWER_H
#define POWER_H

#include "contract_assumed.h"

#define POWER_MAX_LOADS 8

typedef enum {
    ATS_GRID = 0,
    ATS_GRID_FAIL_DEBOUNCE,
    ATS_GEN_START,
    ATS_GEN_RETRY_WAIT,
    ATS_GEN_STABILISE,
    ATS_OPEN_EB,
    ATS_OPEN_GEN,
    ATS_BREAK,
    ATS_CLOSE_GEN,
    ATS_CLOSE_EB,
    ATS_ON_GEN,
    ATS_GRID_RETURN_DEBOUNCE,
    ATS_COOLDOWN,
    ATS_GEN_LOCKOUT,
    ATS_FAULT
} ats_state_t;

typedef enum {
    ATS_FAULT_NONE = 0,
    ATS_FAULT_EB_OPEN,       /* EB did not open when commanded          */
    ATS_FAULT_GEN_OPEN,      /* GEN did not open when commanded         */
    ATS_FAULT_EB_CLOSE,      /* EB did not close                        */
    ATS_FAULT_GEN_CLOSE,     /* GEN did not close                       */
    ATS_FAULT_INTERLOCK      /* both wanted / both feedbacks closed     */
} ats_fault_t;

typedef struct {
    uint32_t grid_fail_debounce_ms;
    uint32_t gen_start_timeout_ms;     /* per attempt: request -> gen_ok  */
    uint32_t gen_retry_pause_ms;       /* between attempts (request OFF)  */
    uint8_t  gen_max_attempts;         /* >= 1                            */
    uint32_t gen_stabilise_ms;         /* gen_ok must stay true this long */
    uint32_t gen_loss_debounce_ms;     /* gen_ok false this long = lost   */
    uint32_t bbm_ms;                   /* break-before-make dead time     */
    uint32_t contactor_timeout_ms;     /* open/close confirmation timeout */
    uint32_t contactor_travel_ms;      /* used when use_feedback == false */
    uint32_t grid_return_debounce_ms;
    uint32_t gen_cooldown_ms;
    uint32_t lockout_auto_retry_ms;    /* 0 = only manual reset           */
    bool     use_feedback;             /* contactor aux contacts wired    */
    uint8_t  n_loads;                  /* <= POWER_MAX_LOADS              */
    uint32_t load_settle_ms;
    uint32_t load_stagger_ms;
    uint8_t  gen_load_mask;            /* loads allowed on generator      */
} power_cfg_t;

typedef struct {
    ms_t now_ms;
    bool grid_ok;
    bool gen_ok;
    bool eb_fb_closed;
    bool gen_fb_closed;
    bool reset_cmd;                    /* edge: clear FAULT / LOCKOUT     */
    bool manual_start;                 /* Fix 5g-4: operator test run: keep the run request ON while on grid (no transfer) */
} power_in_t;

typedef struct {
    bool     init;
    ats_state_t state;
    ms_t     state_since;
    ats_fault_t fault;
    uint8_t  attempt;
    bool     hold_eb;                  /* EB should be closed while starting */
    uint8_t  target;                   /* BREAK target: 0 GRID, 1 GEN     */
    bool     eb_cmd, gen_cmd, gen_start_cmd;   /* granted outputs         */
    ms_t     eb_cmd_since, gen_cmd_since;
    bool     grid_prev, gen_prev;
    ms_t     grid_edge, gen_edge;
    bool     prev_reset;
    uint8_t  supply_src;               /* 0 none, 1 grid, 2 gen           */
    ms_t     supply_since;
} power_state_t;

typedef struct {
    bool     gen_start;                /* run request to generator        */
    bool     eb_close;                 /* grid contactor coil             */
    bool     gen_close;                /* generator contactor coil        */
    uint8_t  load_mask;                /* bit i = load i enabled          */
    ats_state_t state;
    ats_fault_t fault;
    bool     on_grid, on_gen;          /* confirmed supplying             */
    bool     alarm_gen_start_fail;     /* LOCKOUT                         */
    bool     alarm_fault;              /* FAULT                           */
    bool     interlock_denied;         /* a requested close was held back */
    bool     interlock_trip;           /* both were requested at once     */
} power_out_t;

void power_init(power_state_t *st);
void power_tick(const power_cfg_t *cfg, power_state_t *st,
                const power_in_t *in, power_out_t *out);

/*
 * The software interlock, exposed so it can be tested in isolation.
 * Returns true when BOTH were requested (conflict); grants are then both false.
 */
bool power_interlock_filter(const power_cfg_t *cfg, const power_state_t *st,
                            const power_in_t *in, bool want_eb, bool want_gen,
                            bool *grant_eb, bool *grant_gen);

#endif /* POWER_H */

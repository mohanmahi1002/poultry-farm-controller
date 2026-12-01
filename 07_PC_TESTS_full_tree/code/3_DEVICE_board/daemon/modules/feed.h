/*
 * feed.h -- feed line sequencer: silo motor M1 (upstream) and distribution
 * motor M4 (downstream). Pure tick style.
 *
 * Interpretation used (stated because the Shared Contract was unavailable):
 *   M1 = silo auger, fills the line hopper.   M4 = distribution line to the pans.
 *   hopper_low  = level at/below the LOW mark  (needs feed -> cycle request)
 *   hopper_high = level at/above the HIGH mark (full -> end of cycle)
 *   pan_full    = end-of-line pan sensor covered (line is full -> stop)
 *
 * Sequencing:
 *   START : M4 (downstream) ON first, M1 ON after downstream_lead_ms.
 *   STOP  : M1 (upstream) OFF first, M4 keeps running for run_on_ms to clear
 *           the line, then OFF.  Normal stop reasons: hopper HIGH, end-of-line
 *           pan full (shorter run-on), schedule window closed.
 *   EMERGENCY (generator running, extreme heat, sensor fault): both OFF at once.
 *
 * Failure handling: a cycle FAILS if a motor fault/overload input is active,
 * run feedback is missing (if used), or max_run_ms passes without hopper
 * HIGH / pan full.  First failure -> wait retry_pause_ms and retry ONCE.
 * Second failure in a row -> ALARM (latched, motors off) until reset_cmd.
 *
 * Start gating: each motor must have been OFF for min_off_ms; at most
 * max_starts_per_hour cycle starts in any rolling 60 min (0 = unlimited);
 * inside a schedule window; no block active.  After boot the min-OFF timer
 * starts at boot (no instant start).
 *
 * Sensor self-checks: hopper HIGH and LOW both active, or any invalid flag
 * (open circuit / out of range) -> sensor fault. Hopper/pan faults block
 * feeding. Invalid temperature or time are flagged; whether they block is
 * configurable. A pan sensor stuck "full" for pan_stuck_ms raises a flag only.
 */
#ifndef FEED_H
#define FEED_H

#include "contract_assumed.h"

#define FEED_MAX_WINDOWS 6
#define FEED_MAX_STARTS  16

typedef struct {
    uint16_t start_min;      /* minute of day 0..1439 (window start, inclusive) */
    uint16_t end_min;        /* exclusive; end < start wraps past midnight      */
} feed_window_t;

typedef struct {
    uint32_t downstream_lead_ms;
    uint32_t run_on_ms;
    uint32_t pan_full_run_on_ms;
    uint32_t max_run_ms;             /* 0 = disabled (not recommended) */
    uint32_t retry_pause_ms;
    uint32_t min_off_ms;
    uint8_t  max_starts_per_hour;
    uint8_t  n_windows;              /* 0 = no schedule restriction */
    feed_window_t win[FEED_MAX_WINDOWS];
    bool     allow_without_time;     /* feed even if clock invalid */
    bool     heat_enabled;
    float    heat_block_c;
    float    heat_hyst_c;
    bool     temp_invalid_blocks;
    bool     use_run_fb;
    uint32_t run_fb_confirm_ms;
    uint32_t pan_stuck_ms;           /* 0 = disabled */
} feed_cfg_t;

typedef struct {
    ms_t     now_ms;
    bool     hopper_high, hopper_low, hopper_valid;
    bool     pan_full, pan_valid;
    bool     gen_active;             /* site running on generator */
    float    temp_c;  bool temp_valid;
    uint16_t minute_of_day; bool time_valid;
    bool     m1_fault, m4_fault;     /* overload / trip inputs */
    bool     m1_run_fb, m4_run_fb;
    bool     reset_cmd;              /* edge: clear feed ALARM */
    bool     start_req;              /* Fix 5g-3: operator start. Counts as "hopper LOW" for this tick only; every block / gate still applies */
    bool     schedule_end;           /* configured one-shot feed duration elapsed: stop sequence gracefully */
    bool     hold;                   /* Fix 5g-3: operator stop (level). Block bit FEED_BLK_MANUAL: stops a running cycle at once, no new start */
} feed_in_t;

typedef enum {
    FEED_IDLE = 0,
    FEED_START_M4,
    FEED_RUN,
    FEED_RUNON,
    FEED_RETRY_WAIT,
    FEED_ALARM
} feed_state_t;

typedef enum { STOP_NONE = 0, STOP_HOPPER, STOP_PAN, STOP_WINDOW } feed_stop_t;

enum {  /* sensor_fault bits */
    FEED_SF_HOPPER = 1u << 0,   /* invalid or HIGH&LOW both active */
    FEED_SF_PAN    = 1u << 1,
    FEED_SF_TEMP   = 1u << 2,
    FEED_SF_TIME   = 1u << 3,
    FEED_SF_PAN_STUCK = 1u << 4
};
enum {  /* block bits */
    FEED_BLK_GEN    = 1u << 0,
    FEED_BLK_HEAT   = 1u << 1,
    FEED_BLK_SENSOR = 1u << 2,
    FEED_BLK_TIME   = 1u << 3,
    FEED_BLK_MANUAL = 1u << 4   /* Fix 5g-3 */
};

typedef struct {
    bool          init;
    feed_state_t  state;
    ms_t          state_since, cycle_start;
    feed_stop_t   stop_reason;
    uint8_t       fails;
    bool          m1, m4;
    ms_t          m1_on_since, m4_on_since, m1_off_since, m4_off_since;
    ms_t          start_ts[FEED_MAX_STARTS];
    uint8_t       start_head, start_n;
    bool          heat_blocked;
    bool          pan_prev;  ms_t pan_edge;
    bool          prev_reset;
} feed_node_state_t;


typedef struct {
    bool          m1, m4;
    feed_state_t  state;
    bool          alarm_feed_fail;
    uint8_t       sensor_fault;
    uint8_t       blocks;
    bool          in_window;
    uint8_t       starts_last_hour;
} feed_out_t;

void feed_init(feed_node_state_t *st);
void feed_tick(const feed_cfg_t *cfg, feed_node_state_t *st,
               const feed_in_t *in, feed_out_t *out);

/* Schedule helper (public for tests / UI). */
bool feed_in_window(const feed_cfg_t *cfg, uint16_t minute_of_day);

#endif /* FEED_H */

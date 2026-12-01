/*
 * alarms.h -- alarm manager (CRITICAL / WARNING), pure tick style.
 *
 * Per channel: delay-on, delay-off, hysteresis (analog), latch or auto-clear,
 * acknowledge, de-duplication, invalid-sensor handling.
 * Global: mute, buzzer pattern logic, alarm relay.
 *
 * Channel life cycle:
 *   IDLE -> PENDING (condition true, waiting delay_on)
 *        -> ACTIVE  (raised; unacked until ack)
 *        -> IDLE    (auto-clear: condition gone for delay_off)
 *        -> RTN     (latching: condition gone, NOT yet acked -> stays until ack)
 *   An alarm acked while still active clears by itself when the condition
 *   goes away (ack already given).
 *
 * De-duplication:
 *   - One RAISED event per activation, regardless of how often the input
 *     chatters (delay_on/off and hysteresis absorb chatter; re-trips while
 *     ACTIVE/RTN never re-raise).
 *   - Channels sharing a non-zero dedup_group are one "cause": while any
 *     member is ACTIVE, further members activate silently (no event, no
 *     buzzer restart/un-mute) and inherit that group's ack state.
 *
 * Buzzer:
 *   unacked CRITICAL  -> fast beep (crit_on_ms/crit_off_ms; off=0 => steady)
 *   else unacked WARN -> slow beep (warn_on_ms/warn_off_ms)
 *   acked / muted     -> silent
 *   Mute (rising edge) silences the buzzer until a NEW alarm is raised, or,
 *   if mute_timeout_ms != 0, until that time passes while a CRITICAL is
 *   still unacked (re-sound).
 *
 * Relay: asserted ("alarm state") while any CRITICAL alarm is ACTIVE or
 * awaiting ack (RTN), and for WARNING too if relay_on_warning. The relay is
 * NOT affected by ack or mute. Wire it fail-safe (energised = healthy, so
 * loss of power/daemon = alarm); this module outputs the logical alarm state.
 */
#ifndef ALARMS_H
#define ALARMS_H

#include "contract_assumed.h"

#define ALARM_MAX_CHANNELS 16
#define ALARM_MAX_EVENTS   16

typedef enum {
    ALARM_KIND_DIGITAL = 0,  /* value > 0.5 means condition true            */
    ALARM_KIND_HIGH,         /* trips at value >= trip, clears at <= clear  */
    ALARM_KIND_LOW           /* trips at value <= trip, clears at >= clear  */
} alarm_kind_t;

typedef struct {
    bool          enabled;
    alarm_level_t level;
    alarm_kind_t  kind;
    float         trip;
    float         clear;          /* hysteresis: HIGH needs clear<=trip, LOW clear>=trip */
    uint32_t      delay_on_ms;
    uint32_t      delay_off_ms;
    bool          latching;       /* true: needs ack after return-to-normal */
    bool          fault_on_invalid; /* invalid sample => condition TRUE; else hold */
    uint8_t       dedup_group;    /* 0 = none */
} alarm_chan_cfg_t;

typedef struct {
    uint8_t          n;           /* channels in use (<= ALARM_MAX_CHANNELS) */
    alarm_chan_cfg_t ch[ALARM_MAX_CHANNELS];
    uint32_t crit_on_ms, crit_off_ms;
    uint32_t warn_on_ms, warn_off_ms;
    uint32_t mute_timeout_ms;     /* 0 = mute lasts until next new alarm */
    bool     relay_on_warning;
} alarm_cfg_t;

typedef struct { float value; bool valid; } alarm_sample_t;

typedef struct {
    ms_t           now_ms;
    alarm_sample_t s[ALARM_MAX_CHANNELS];
    bool           ack_cmd;       /* acknowledge all (edge)  */
    uint16_t       ack_mask;      /* Fix 5g-5: acknowledge these channels (bit i = channel i) in THIS tick. Not an edge: the caller sets it for one tick only */
    bool           mute_cmd;      /* mute buzzer    (edge)   */
} alarm_in_t;

typedef enum {
    ALARM_PH_IDLE = 0,
    ALARM_PH_PENDING,
    ALARM_PH_ACTIVE,
    ALARM_PH_RTN            /* latched, returned to normal, awaiting ack */
} alarm_phase_t;

typedef struct {
    alarm_phase_t phase;
    ms_t          t_ref;      /* pending start */
    ms_t          t_clear;    /* condition-gone start */
    bool          clearing;
    bool          acked;
    uint32_t      occurrences;
} alarm_chan_state_t;

typedef struct {
    bool     init;
    bool     prev_ack, prev_mute;
    bool     muted;
    ms_t     mute_since;
    uint8_t  buz_mode;        /* 0 none, 1 warning, 2 critical */
    ms_t     buz_t0;
    alarm_chan_state_t ch[ALARM_MAX_CHANNELS];
} alarm_state_t;

typedef enum {
    ALARM_EV_RAISED = 0,
    ALARM_EV_ACKED,
    ALARM_EV_RETURNED,      /* latched alarm back to normal, awaiting ack */
    ALARM_EV_CLEARED
} alarm_event_type_t;

typedef struct {
    alarm_event_type_t type;
    uint8_t            channel;
    alarm_level_t      level;
} alarm_event_t;

typedef struct {
    uint16_t active_mask;     /* ACTIVE channels            */
    uint16_t unacked_mask;    /* ACTIVE-unacked + RTN       */
    uint16_t rtn_mask;        /* latched, awaiting ack      */
    uint8_t  n_active, n_crit_active, n_warn_active;
    bool     any_unacked;
    bool     buzzer;
    bool     relay;           /* logical alarm state        */
    bool     muted;
    uint8_t  n_events;
    bool     events_dropped;
    alarm_event_t ev[ALARM_MAX_EVENTS];
} alarm_out_t;

void alarms_init(alarm_state_t *st);
void alarms_tick(const alarm_cfg_t *cfg, alarm_state_t *st,
                 const alarm_in_t *in, alarm_out_t *out);

/* Config sanity check (hysteresis direction, bounds). */
bool alarms_cfg_valid(const alarm_cfg_t *cfg);

#endif /* ALARMS_H */

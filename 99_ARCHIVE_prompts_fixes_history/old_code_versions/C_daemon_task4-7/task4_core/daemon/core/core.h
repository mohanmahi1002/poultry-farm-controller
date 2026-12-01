/*
 * core.h - control core library (pure C11, NO OS / hardware / libc-time calls).
 *
 * One entry point:  core_tick(settings, inputs, state, outputs, now_ms)
 *
 * Units (a daemon wrapper converts from/to its own units):
 *   temperature  int16, 0.1 degC     (250 = 25.0 C)
 *   humidity     int16, 0.1 %RH      (500 = 50.0 %)
 *   time         uint32 ms, free-running, wrap-safe (49.7 d); only differences are used
 *   minute_of_day 0..1439, supplied by caller (core never reads a clock)
 *
 * NOTE: written WITHOUT the Shared Contract (not provided). Field names, units and the
 * decision order below are my assumptions; map them to the contract in daemon glue.
 *
 * DECISION ORDER (each tick):
 *   1 validate settings (bad -> fail-safe outputs, CORE_ERR_SETTINGS)
 *   2 sensor tracking (dropout hold, SENSOR_LOST after sensor_lost_ms, debounced recovery)
 *   3 effective target (age curve; RH shift in TEMP mode)
 *   4 phase: SENSOR_LOST (no valid temp) > CRITICAL (critical heat) > NORMAL
 *   5 fans: CRITICAL=all ON | SENSOR_LOST=fallback pattern | NORMAL=CYCLE or TEMP engine
 *   6 fan-failure suspicion monitor (uses final fan outputs)
 *   7 cooling pad (needs fan airflow, sump float, HOT / DRY demand, pulse)
 *   8 heater (interlocks: sensor, phase, HW ok, pad off, fan count)
 *   9 lights program
 *  10 alarm word
 * Not handled here: alarm delivery, feed, power (other tasks).
 */
#ifndef CORE_H
#define CORE_H
#include <stdint.h>
#include <stdbool.h>

#define CORE_MAX_FANS 8
#define CORE_MAX_CURVE 8
#define CORE_MAX_LIGHT_WIN 4

#define CORE_OK 0
#define CORE_ERR_ARG (-1)
#define CORE_ERR_SETTINGS (-2)

#define CORE_ALM_CRITICAL_HEAT (1u << 0)
#define CORE_ALM_SENSOR_LOST (1u << 1)
#define CORE_ALM_FAN_FAIL_SUSPECT (1u << 2)
#define CORE_ALM_SUMP_LOW (1u << 3)
#define CORE_ALM_HEATER_HW_FAULT (1u << 4)
#define CORE_ALM_BAD_SETTINGS (1u << 5)

typedef enum { CORE_FAN_CYCLE = 0, CORE_FAN_TEMP = 1 } core_fan_mode_t;
typedef enum { CORE_PHASE_NORMAL = 0, CORE_PHASE_CRITICAL, CORE_PHASE_SENSOR_LOST } core_phase_t;

typedef struct { uint16_t age_days; int16_t target_dC; } core_curve_pt_t;
typedef struct { uint16_t on_min, off_min; } core_light_win_t; /* on==off => ignored; on>off wraps midnight */

typedef struct {
	/* general */
	uint8_t fan_count;                 /* 1..CORE_MAX_FANS */
	core_fan_mode_t fan_mode;
	int16_t target_dC;
	bool use_age_curve; uint8_t curve_count; core_curve_pt_t curve[CORE_MAX_CURVE]; /* ages strictly ascending */
	int16_t critical_dC, critical_hyst_dC;   /* critical > target */

	/* CYCLE fans: X on / Y off. off==0 -> always on. */
	uint32_t cycle_on_ms, cycle_off_ms, cycle_stagger_ms;
	int16_t cycle_hot_above_dC, cycle_hot_hyst_dC; /* hot-cooling override above target+x */
	uint8_t cycle_hot_fans;            /* fans forced ON in override, 0 = all */

	/* TEMP fans: fan k+1 on at target + k*step; off at that - hyst */
	int16_t temp_step_dC, temp_hyst_dC;
	uint32_t temp_min_on_ms, temp_min_off_ms, temp_start_delay_ms;
	bool temp_rotate;                  /* advance lead fan when all fans stop */
	uint32_t temp_rotate_ms;           /* >0: also rotate while partially loaded */
	bool rh_enable; int16_t rh_high_dPct, rh_hyst_dPct, rh_target_shift_dC; /* RH high -> target lowered */

	/* sensor lost */
	uint32_t sensor_lost_ms, sensor_recover_ms, fb_on_ms, fb_off_ms;

	/* fan-failure suspicion: fans on, T>=target, still rising by >= rise over window */
	bool ff_enable; uint32_t ff_window_ms; int16_t ff_rise_dC;

	/* cooling pad */
	bool pad_enable;
	int16_t pad_hot_above_dC, pad_hot_hyst_dC;                       /* HOT case: T >= target+x */
	bool pad_dry_enable; int16_t pad_dry_rh_on_dPct, pad_dry_rh_off_dPct, pad_dry_min_temp_dC; /* DRY case */
	uint8_t pad_min_fans; uint32_t pad_airflow_delay_ms;             /* airflow permissive */
	uint32_t pad_pulse_on_ms, pad_pulse_off_ms;                      /* both >0 = pulse mode */
	uint32_t sump_debounce_ms;

	/* heater: on when T <= target-on_below, off when T >= target-off_below */
	bool heater_enable;
	int16_t heater_on_below_dC, heater_off_below_dC;
	uint32_t heater_min_on_ms, heater_min_off_ms, heater_max_on_ms;  /* max_on 0 = none */
	uint8_t heater_max_fans;                                         /* blocked if more fans on */

	/* lights */
	uint8_t light_count; core_light_win_t light[CORE_MAX_LIGHT_WIN];
} core_settings_t;

typedef struct {
	int16_t temp_dC; bool temp_valid;
	int16_t rh_dPct; bool rh_valid;
	uint16_t age_days;
	uint16_t minute_of_day; bool time_valid;
	bool sump_ok;        /* float: true = enough water */
	bool heater_hw_ok;   /* external thermal cut-out / contactor feedback ok */
} core_inputs_t;

typedef struct { bool set; uint32_t t0, on, off, stag; uint8_t cnt; } core_cycle_t;

typedef struct { /* opaque to callers: zero it (core_state_init) and pass it back every tick */
	bool initialized; core_phase_t phase; core_fan_mode_t mode_applied;
	bool prev_valid, lost, crit; uint32_t valid_since, invalid_since; int16_t last_temp;
	bool fan_on[CORE_MAX_FANS]; uint32_t fan_chg[CORE_MAX_FANS];
	core_cycle_t cyc, fb; bool hot;
	uint8_t stage, rot; uint32_t stage_chg, rot_chg; bool rh_active;
	bool ff_win, ff_alarm; uint32_t ff_start; int16_t ff_ref;
	bool pad_on, pad_hot, pad_dry, air_ok, pulse_run, pulse_on, sump_raw, sump_db;
	uint32_t air_since, pulse_chg, sump_chg;
	bool heater_on; uint32_t heater_chg;
	bool light;
} core_state_t;

typedef struct {
	bool fan[CORE_MAX_FANS];
	bool pad_pump, heater, light;
	uint32_t alarms;              /* CORE_ALM_* flags (state, not delivery) */
	core_phase_t phase;
	int16_t eff_target_dC;
	uint8_t fans_on;
} core_outputs_t;

void core_settings_default(core_settings_t *s);
int core_settings_validate(const core_settings_t *s);   /* CORE_OK or CORE_ERR_SETTINGS */
void core_state_init(core_state_t *st);
/* Returns CORE_OK, CORE_ERR_ARG (NULL), CORE_ERR_SETTINGS (outputs = fail-safe: fans ON, rest OFF). */
int core_tick(const core_settings_t *s, const core_inputs_t *in, core_state_t *st,
              core_outputs_t *out, uint32_t now_ms);
#endif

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
 * FAN MODEL (Fix 2: up to 16 fans, per-fan installed / role / mode):
 *   slot i = fan F(i+1). Slots 0..fan_count-1 are the channels the daemon drives.
 *   use_fan_cfg == false (legacy, default): every slot < fan_count is installed, role = fan_mode, mode AUTO.
 *   use_fan_cfg == true : fan_cfg[i] = { installed, role (CYCLE|TEMP), ctl (AUTO|MANUAL_ON|MANUAL_OFF), group }.
 *     - not installed      -> ignored entirely: output always OFF, in no count, no timer, no stage, not even in CRITICAL.
 *     - ctl MANUAL_ON/OFF  -> held ON/OFF, outside every timer and every TEMP stage. Only CRITICAL heat overrides it
 *                             (all installed fans ON). The manual EXPIRY timer stays in the daemon (cmdq).
 *     - role CYCLE + AUTO  -> shared X-on / Y-off timer, staggered by rank among the installed CYCLE fans.
 *     - role TEMP + AUTO   -> temperature stages among the TEMP+AUTO fans only. group 0 = one fan per stage;
 *                             group g>0 = all fans with the same g start and stop together (one stage, placed where
 *                             its first fan (lowest slot) is).
 *   Any mix is allowed: all CYCLE, all TEMP, or both. Zero TEMP fans is legal (see outputs.fans_temp, the UI must warn).
 *   Lead fan (rotation): st->rot = SLOT number of the first stage. core_set_lead_fan() restores it after reboot.
 *
 * DECISION ORDER (each tick):
 *   1 validate settings (bad -> fail-safe outputs, CORE_ERR_SETTINGS)
 *   2 sensor tracking (dropout hold, SENSOR_LOST after sensor_lost_ms, debounced recovery)
 *   3 effective target (age curve; RH shift when at least one TEMP fan is installed)
 *   4 phase: SENSOR_LOST (no valid temp) > CRITICAL (critical heat) > NORMAL
 *   5 fans: CRITICAL = all installed ON | SENSOR_LOST = fallback pattern for all installed AUTO fans (both roles)
 *           | NORMAL = MANUAL hold, CYCLE timer (+ hot override on CYCLE AUTO fans only), TEMP stages
 *   6 fan-failure suspicion monitor (uses final fan outputs)
 *   7 cooling pad (needs fan airflow, sump float, HOT / DRY demand, pulse)
 *   8 heater (interlocks: sensor, phase, HW ok, pad off, fan count)
 *   9 lights program (by flock day if light_prog is set, else minute-of-day windows)
 *  10 alarm word
 * Not handled here: alarm delivery, feed, power (other tasks).
 */
#ifndef CORE_H
#define CORE_H
#include <stdint.h>
#include <stdbool.h>

#define CORE_MAX_FANS 16
#define CORE_MAX_CURVE 8
#define CORE_MAX_LIGHT_WIN 4
#define CORE_MAX_LIGHT_PROG 24   /* rows of the flock-day light program */
#define CORE_MAX_STAGE_GROUP 8   /* stage group numbers 1..8 (0 = no group) */

#define CORE_OK 0
#define CORE_ERR_ARG (-1)
#define CORE_ERR_SETTINGS (-2)

#define CORE_ALM_CRITICAL_HEAT (1u << 0)
#define CORE_ALM_SENSOR_LOST (1u << 1)
#define CORE_ALM_FAN_FAIL_SUSPECT (1u << 2)
#define CORE_ALM_SUMP_LOW (1u << 3)
#define CORE_ALM_HEATER_HW_FAULT (1u << 4)
#define CORE_ALM_BAD_SETTINGS (1u << 5)

/* NOTE: the name core_fan_mode_t is historical. It is the fan ROLE (CYCLE or TEMP). The AUTO/MANUAL "mode" of the
 * master prompt is core_fan_ctl_t below. core_fan_role_t is the same type under its right name. */
typedef enum { CORE_FAN_CYCLE = 0, CORE_FAN_TEMP = 1 } core_fan_mode_t;
typedef core_fan_mode_t core_fan_role_t;
typedef enum { CORE_CTL_AUTO = 0, CORE_CTL_MANUAL_ON = 1, CORE_CTL_MANUAL_OFF = 2 } core_fan_ctl_t;
typedef enum { CORE_PHASE_NORMAL = 0, CORE_PHASE_CRITICAL, CORE_PHASE_SENSOR_LOST } core_phase_t;

typedef struct { uint16_t age_days; int16_t target_dC; } core_curve_pt_t;
typedef struct { uint16_t on_min, off_min; } core_light_win_t; /* on==off => ignored; on>off wraps midnight */
/* One row of the flock-day light program. Rows with the SAME from_day form one set of windows (several windows per day).
 * Rows are sorted by from_day (equal allowed). The set with the highest from_day <= age_days is used. */
typedef struct { uint16_t from_day, on_min, off_min; } core_light_prog_t;
typedef struct { bool installed; core_fan_role_t role; core_fan_ctl_t ctl; uint8_t group; } core_fan_cfg_t;

typedef struct {
	/* general */
	uint8_t fan_count;                 /* 1..CORE_MAX_FANS: number of fan slots (channels) the daemon drives */
	core_fan_mode_t fan_mode;          /* legacy: role of every fan when use_fan_cfg is false */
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

	/* Fix 2 (appended at the end so older field offsets do not move) */
	bool use_fan_cfg;                      /* true: fan_cfg[] below is used; false: legacy fan_count/fan_mode */
	core_fan_cfg_t fan_cfg[CORE_MAX_FANS]; /* per-fan installed / role / ctl / stage group */
	uint8_t light_prog_count; core_light_prog_t light_prog[CORE_MAX_LIGHT_PROG]; /* if count > 0 it replaces light[] */
	/* Contract-E Setpoints controls. Appended to preserve all existing offsets. */
	bool pad_hot_enable; bool pad_abs_temp_enable; int16_t pad_temp_limit_dC; /* absolute HOT threshold, 0.1 C */
	bool pad_rh_block_enable; int16_t pad_rh_block_dPct; /* inhibit pad at/above this RH, 0.1 % */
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
	bool initialized; core_phase_t phase;
	bool prev_valid, lost, crit; uint32_t valid_since, invalid_since; int16_t last_temp;
	bool fan_on[CORE_MAX_FANS]; uint32_t fan_chg[CORE_MAX_FANS];
	core_cycle_t cyc, fb; bool hot;
	uint8_t stage, rot; uint32_t stage_chg, rot_chg; bool rh_active; /* rot = SLOT of the lead (first) stage */
	uint32_t plan_sig; bool lead_req;  /* plan_sig: fingerprint of installed/role/group; lead_req: keep rot over a state reset */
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
	uint8_t fans_installed, fans_temp, fans_cycle; /* installed fans, installed TEMP-role, installed CYCLE-role.
	                                                  fans_temp == 0 -> the website must show a warning (master 4) */
} core_outputs_t;

void core_settings_default(core_settings_t *s);
int core_settings_validate(const core_settings_t *s);   /* CORE_OK or CORE_ERR_SETTINGS */
/* Turn the legacy fan_count / fan_mode into the per-fan block: slots < fan_count installed with role fan_mode, ctl AUTO,
 * group 0; the other slots not installed; use_fan_cfg = true. Use it as the starting point for the settings layer. */
void core_settings_expand_fans(core_settings_t *s);
void core_state_init(core_state_t *st);
/* Restore the lead (first) fan after a reboot. slot = fan slot number, 0 = F01. Safe to call before the first tick
 * (the first tick would otherwise reset the state). A slot that is no TEMP unit simply starts at the next one. */
void core_set_lead_fan(core_state_t *st, uint8_t slot);
uint8_t core_get_lead_fan(const core_state_t *st);   /* what the daemon saves to eMMC */
/* Returns CORE_OK, CORE_ERR_ARG (NULL), CORE_ERR_SETTINGS (outputs = fail-safe: fans ON, rest OFF). */
int core_tick(const core_settings_t *s, const core_inputs_t *in, core_state_t *st,
              core_outputs_t *out, uint32_t now_ms);
#endif

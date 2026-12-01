/* Scenario runner for core. Pure C11, stdio only. Usage: test_core [-v] [name-substring] */
#include "../core/core.h"
#include <stdio.h>
#include <string.h>

typedef struct { core_settings_t s; core_inputs_t in; core_state_t st; core_outputs_t out; uint32_t now, t0; int rc; } sim_t;
static sim_t M;
static int g_fail, g_verbose;

#define CHK(c) do { if (!(c)) { g_fail++; if (g_fail <= 4 || g_verbose) \
	printf("    check failed: %s  (line %d, t=+%us)\n", #c, __LINE__, (unsigned)((M.now - M.t0) / 1000)); } } while (0)

static void tick(void) { M.rc = core_tick(&M.s, &M.in, &M.st, &M.out, M.now); }
static void run_s(unsigned sec) { while (sec--) { M.now += 1000; tick(); } }
static void T(int t) { M.in.temp_dC = (int16_t)t; M.in.temp_valid = true; }
static int nf(void) { return M.out.fans_on; }
static bool alm(uint32_t b) { return (M.out.alarms & b) != 0; }

static void reset(void)
{
	memset(&M, 0, sizeof M);
	core_settings_default(&M.s); core_state_init(&M.st);
	M.s.temp_min_on_ms = M.s.temp_min_off_ms = M.s.temp_start_delay_ms = 0;
	M.s.temp_rotate = false; M.s.ff_enable = false; M.s.cycle_stagger_ms = 0;
	M.s.fb_on_ms = M.s.fb_off_ms = 20000;
	M.s.heater_min_on_ms = M.s.heater_min_off_ms = 0; M.s.pad_airflow_delay_ms = 0;
	M.in.temp_dC = 250; M.in.temp_valid = true; M.in.rh_dPct = 500; M.in.rh_valid = true;
	M.in.minute_of_day = 720; M.in.time_valid = true; M.in.sump_ok = true; M.in.heater_hw_ok = true;
	M.now = M.t0 = 100000;
}
static void cycle_cfg(unsigned cnt, uint32_t on, uint32_t off)
{
	M.s.fan_mode = CORE_FAN_CYCLE; M.s.fan_count = (uint8_t)cnt; M.s.cycle_on_ms = on; M.s.cycle_off_ms = off;
}

/* ---------------- CYCLE ---------------- */
static void sc_cycle_starts_on(void) { reset(); cycle_cfg(2, 10000, 20000); tick(); CHK(M.rc == 0); CHK(M.out.fan[0] && M.out.fan[1]); }
static void sc_cycle_timing(void)
{
	reset(); cycle_cfg(2, 10000, 20000); tick();
	for (unsigned sec = 0; sec < 90; sec++) { if (sec) run_s(1); CHK(M.out.fan[0] == ((sec % 30) < 10)); }
}
static void sc_cycle_stagger(void)
{
	reset(); cycle_cfg(3, 10000, 20000); M.s.cycle_stagger_ms = 2000; tick();
	CHK(M.out.fan[0] && !M.out.fan[1] && !M.out.fan[2]);
	run_s(2); CHK(M.out.fan[1] && !M.out.fan[2]);
	run_s(2); CHK(M.out.fan[2]);
	run_s(6); CHK(!M.out.fan[0] && M.out.fan[1]);          /* t=10: fan0 off, fan1 on until 12 */
}
static void sc_cycle_restart_on_xy_change(void)
{
	reset(); cycle_cfg(1, 10000, 20000); tick(); run_s(15); CHK(!M.out.fan[0]);
	M.s.cycle_on_ms = 12000; run_s(1); CHK(M.out.fan[0]);   /* restarted in ON */
	run_s(10); CHK(M.out.fan[0]); run_s(2); CHK(!M.out.fan[0]);
	M.s.cycle_off_ms = 5000; run_s(1); CHK(M.out.fan[0]);   /* Y change restarts too */
}
static void sc_cycle_hot_override(void)
{
	reset(); cycle_cfg(3, 10000, 20000); tick(); run_s(15); CHK(nf() == 0);
	T(290); run_s(1); CHK(nf() == 3);
	T(272); run_s(1); CHK(nf() == 3);                         /* inside hysteresis: stays */
	M.s.cycle_hot_fans = 2; T(290); run_s(1); CHK(nf() >= 2);
}
static void sc_cycle_hot_release_restarts_on(void)
{
	reset(); cycle_cfg(1, 10000, 20000); tick(); run_s(15); T(290); run_s(1); CHK(M.out.fan[0]);
	T(260); run_s(1); CHK(M.out.fan[0]);                      /* released, cycle restarted in ON */
	run_s(8); CHK(M.out.fan[0]); run_s(2); CHK(!M.out.fan[0]);
}

/* ---------------- TEMP ---------------- */
static void sc_temp_below_target_off(void) { reset(); T(240); tick(); run_s(5); CHK(nf() == 0); }
static void sc_temp_one_by_one(void)
{
	reset(); T(240); tick(); run_s(3); CHK(nf() == 0);
	T(250); run_s(3); CHK(nf() == 1); T(255); run_s(3); CHK(nf() == 1);
	T(260); run_s(3); CHK(nf() == 2); T(270); run_s(3); CHK(nf() == 3);
	T(280); run_s(3); CHK(nf() == 4); T(300); run_s(3); CHK(nf() == 4);
	T(265); run_s(6); CHK(nf() == 3);
}
static void sc_temp_hysteresis(void)
{
	reset(); T(260); tick(); run_s(4); CHK(nf() == 2);
	T(256); run_s(3); CHK(nf() == 2); T(254); run_s(3); CHK(nf() == 1);
	T(246); run_s(3); CHK(nf() == 1); T(244); run_s(3); CHK(nf() == 0);
}
static void sc_temp_min_on(void)
{
	reset(); M.s.temp_min_on_ms = 30000; T(250); tick(); CHK(nf() == 1);
	T(200); run_s(20); CHK(nf() == 1); run_s(11); CHK(nf() == 0);
}
static void sc_temp_min_off(void)
{
	reset(); M.s.temp_min_off_ms = 30000; T(250); tick(); T(200); run_s(1); CHK(nf() == 0);
	T(250); run_s(10); CHK(nf() == 0); run_s(21); CHK(nf() == 1);
}
static void sc_temp_start_delay(void)
{
	reset(); M.s.temp_start_delay_ms = 10000; T(300); tick(); CHK(nf() == 1);
	run_s(9); CHK(nf() == 1); run_s(1); CHK(nf() == 2); run_s(10); CHK(nf() == 3); run_s(10); CHK(nf() == 4);
}
static void sc_temp_rotation(void)
{
	reset(); M.s.fan_count = 3; M.s.temp_rotate = true;
	T(250); tick(); CHK(M.out.fan[0] && !M.out.fan[1]);
	T(200); run_s(2); CHK(nf() == 0);
	T(250); run_s(2); CHK(M.out.fan[1] && !M.out.fan[0]);     /* lead moved to fan1 */
	T(200); run_s(2); T(250); run_s(2); CHK(M.out.fan[2] && nf() == 1);
}
static void sc_temp_rotation_timed(void)
{
	reset(); M.s.fan_count = 3; M.s.temp_rotate = true; M.s.temp_rotate_ms = 60000;
	T(250); tick(); CHK(M.out.fan[0]); run_s(61); CHK(M.out.fan[1] && !M.out.fan[0]);
}
static void sc_temp_age_curve(void)
{
	reset(); M.s.use_age_curve = true; M.s.curve_count = 3;
	M.s.curve[0] = (core_curve_pt_t){0, 320}; M.s.curve[1] = (core_curve_pt_t){14, 280}; M.s.curve[2] = (core_curve_pt_t){28, 240};
	M.in.age_days = 7; T(295); tick(); CHK(M.out.eff_target_dC == 300); CHK(nf() == 0);
	T(300); run_s(1); CHK(nf() == 1);
	M.in.age_days = 21; run_s(1); CHK(M.out.eff_target_dC == 260);
	M.in.age_days = 100; run_s(1); CHK(M.out.eff_target_dC == 240);
}
static void sc_temp_rh_influence(void)
{
	reset(); M.s.rh_enable = true; T(235); M.in.rh_dPct = 500; tick(); CHK(nf() == 0);
	M.in.rh_dPct = 750; run_s(1); CHK(nf() == 1 && M.out.eff_target_dC == 230);
	M.in.rh_dPct = 680; run_s(1); CHK(nf() == 1);
	M.in.rh_dPct = 640; run_s(2); CHK(nf() == 0);
}

/* ---------------- CRITICAL ---------------- */
static void sc_critical_all_on_override(void)
{
	reset(); M.s.temp_min_on_ms = 60000; M.s.temp_start_delay_ms = 10000; T(240); tick();
	T(380); run_s(1); CHK(nf() == 4); CHK(M.out.phase == CORE_PHASE_CRITICAL); CHK(alm(CORE_ALM_CRITICAL_HEAT));
}
static void sc_critical_in_cycle_off_phase(void)
{
	reset(); cycle_cfg(2, 10000, 20000); tick(); run_s(15); CHK(nf() == 0); T(380); run_s(1); CHK(nf() == 2);
}
static void sc_critical_clear_hysteresis(void)
{
	reset(); T(380); tick(); T(370); run_s(1); CHK(M.out.phase == CORE_PHASE_CRITICAL);
	T(360); run_s(1); CHK(M.out.phase == CORE_PHASE_NORMAL); CHK(!alm(CORE_ALM_CRITICAL_HEAT)); CHK(nf() == 4);
}
static void sc_critical_pad_forced_continuous(void)
{
	reset(); M.s.pad_enable = true; M.s.pad_pulse_on_ms = 4000; M.s.pad_pulse_off_ms = 6000;
	T(380); tick(); CHK(M.out.pad_pump); run_s(5); CHK(M.out.pad_pump); run_s(10); CHK(M.out.pad_pump);
}

/* ---------------- SENSOR LOST ---------------- */
static void lose(void) { M.in.temp_valid = false; }
static void sc_sensor_brief_dropout_holds(void)
{
	reset(); T(300); tick(); run_s(5); CHK(nf() == 4);
	lose(); run_s(30); CHK(nf() == 4); CHK(!alm(CORE_ALM_SENSOR_LOST)); CHK(M.out.phase == CORE_PHASE_NORMAL);
}
static void sc_sensor_lost_fallback_pattern(void)
{
	reset(); T(240); tick(); lose(); run_s(59); CHK(!alm(CORE_ALM_SENSOR_LOST));
	run_s(2); CHK(alm(CORE_ALM_SENSOR_LOST)); CHK(M.out.phase == CORE_PHASE_SENSOR_LOST); CHK(nf() == 4); /* starts ON */
	run_s(19); CHK(nf() == 4); run_s(1); CHK(nf() == 0); run_s(19); CHK(nf() == 0); run_s(1); CHK(nf() == 4);
}
static void sc_sensor_recovery_debounced(void)
{
	reset(); T(240); tick(); lose(); run_s(61); CHK(M.out.phase == CORE_PHASE_SENSOR_LOST);
	T(240); tick(); run_s(8); CHK(M.out.phase == CORE_PHASE_SENSOR_LOST);
	run_s(2); CHK(M.out.phase == CORE_PHASE_NORMAL); CHK(!alm(CORE_ALM_SENSOR_LOST));
}
static void sc_sensor_lost_heater_pad_off(void)
{
	reset(); M.s.heater_enable = true; T(150); tick(); CHK(M.out.heater);
	lose(); run_s(1); CHK(!M.out.heater);                      /* heater drops at once */
	reset(); M.s.pad_enable = true; T(290); tick(); run_s(3); CHK(M.out.pad_pump);
	lose(); run_s(62); CHK(M.out.phase == CORE_PHASE_SENSOR_LOST); CHK(!M.out.pad_pump);
}

/* ---------------- FAN FAILURE SUSPICION ---------------- */
static void ff_cfg(void) { M.s.ff_enable = true; M.s.ff_window_ms = 300000; M.s.ff_rise_dC = 5; }
static void ff_raise(void)
{
	ff_cfg(); T(300); tick();
	for (unsigned i = 1; i <= 300; i++) { run_s(1); if (i % 10 == 0) T(M.in.temp_dC + 1); if (i == 290) CHK(!alm(CORE_ALM_FAN_FAIL_SUSPECT)); }
}
static void sc_fanfail_raised_when_rising(void) { reset(); ff_raise(); CHK(alm(CORE_ALM_FAN_FAIL_SUSPECT)); }
static void sc_fanfail_not_raised_flat_or_falling(void)
{
	reset(); ff_cfg(); T(300); tick(); run_s(900); CHK(!alm(CORE_ALM_FAN_FAIL_SUSPECT));
	for (unsigned i = 1; i <= 300; i++) { run_s(1); if (i % 10 == 0) T(M.in.temp_dC - 1); }
	CHK(!alm(CORE_ALM_FAN_FAIL_SUSPECT));
}
static void sc_fanfail_clears(void) { reset(); ff_raise(); CHK(alm(CORE_ALM_FAN_FAIL_SUSPECT)); run_s(301); CHK(!alm(CORE_ALM_FAN_FAIL_SUSPECT)); }
static void sc_fanfail_ignored_below_target(void)
{
	reset(); ff_cfg(); cycle_cfg(1, 100000, 0); T(200); tick();
	for (unsigned i = 1; i <= 600; i++) { run_s(1); if (i % 10 == 0) T(M.in.temp_dC + 1); if (M.in.temp_dC >= 245) break; }
	CHK(!alm(CORE_ALM_FAN_FAIL_SUSPECT));
}

/* ---------------- COOLING PAD ---------------- */
static void pad_cfg(void) { M.s.pad_enable = true; M.s.pad_airflow_delay_ms = 5000; }
static void sc_pad_hot_needs_airflow_delay(void)
{
	reset(); pad_cfg(); T(290); tick(); CHK(nf() >= 1); CHK(!M.out.pad_pump);
	run_s(4); CHK(!M.out.pad_pump); run_s(1); CHK(M.out.pad_pump);
	T(268); run_s(2); CHK(!M.out.pad_pump);                    /* HOT demand released (<=270) */
}
static void sc_pad_blocked_without_airflow(void)
{
	reset(); pad_cfg(); cycle_cfg(1, 10000, 20000); M.s.cycle_hot_above_dC = 500; M.s.pad_airflow_delay_ms = 2000;
	T(290); tick(); CHK(!M.out.pad_pump); run_s(2); CHK(M.out.pad_pump);
	run_s(8); CHK(!M.out.fan[0] && !M.out.pad_pump);           /* fan off -> pad off immediately */
	run_s(20); CHK(M.out.fan[0] && !M.out.pad_pump); run_s(2); CHK(M.out.pad_pump);
}
static void sc_pad_dry_case(void)
{
	reset(); pad_cfg(); M.s.pad_dry_enable = true; T(260); M.in.rh_dPct = 350; tick(); run_s(4);
	CHK(nf() == 2); CHK(!M.out.pad_pump); run_s(1); CHK(M.out.pad_pump);
	M.in.rh_dPct = 520; run_s(1); CHK(!M.out.pad_pump);
	M.in.rh_dPct = 350; run_s(1); CHK(M.out.pad_pump);
	T(240); run_s(5); CHK(nf() == 0); CHK(!M.out.pad_pump);    /* no airflow -> no pad even when dry */
}
static void sc_pad_dry_min_temp(void)
{
	reset(); pad_cfg(); M.s.pad_dry_enable = true; M.s.pad_airflow_delay_ms = 0; cycle_cfg(1, 100000, 0);
	T(180); M.in.rh_dPct = 300; tick(); run_s(2); CHK(!M.out.pad_pump);
	T(210); run_s(1); CHK(M.out.pad_pump);
}
static void sc_pad_pulse_mode(void)
{
	reset(); pad_cfg(); M.s.pad_airflow_delay_ms = 0; M.s.pad_pulse_on_ms = 4000; M.s.pad_pulse_off_ms = 6000;
	T(290); tick(); CHK(M.out.pad_pump); run_s(3); CHK(M.out.pad_pump); run_s(1); CHK(!M.out.pad_pump);
	run_s(5); CHK(!M.out.pad_pump); run_s(1); CHK(M.out.pad_pump);
}
static void sc_pad_sump_float(void)
{
	reset(); pad_cfg(); M.s.pad_airflow_delay_ms = 0; T(290); tick(); run_s(1); CHK(M.out.pad_pump);
	M.in.sump_ok = false; run_s(1); run_s(2); CHK(M.out.pad_pump); CHK(!alm(CORE_ALM_SUMP_LOW));
	run_s(1); CHK(!M.out.pad_pump); CHK(alm(CORE_ALM_SUMP_LOW));
	M.in.sump_ok = true; run_s(1); run_s(3); CHK(M.out.pad_pump); CHK(!alm(CORE_ALM_SUMP_LOW));
}
static void sc_pad_absolute_temp_limit(void)
{
	reset(); pad_cfg(); M.s.pad_airflow_delay_ms = 0; cycle_cfg(1, 100000, 0); M.s.pad_abs_temp_enable = true; M.s.pad_temp_limit_dC = 280; M.s.pad_hot_enable = true;
	run_s(3); T(279); tick(); CHK(!M.out.pad_pump);
	T(280); run_s(1); CHK(M.out.pad_pump);
	T(269); run_s(1); CHK(!M.out.pad_pump);
}
static void sc_pad_rh_block_limit(void)
{
	reset(); pad_cfg(); M.s.pad_airflow_delay_ms = 0; cycle_cfg(1, 100000, 0); M.s.pad_rh_block_enable = true; M.s.pad_rh_block_dPct = 800;
	run_s(3); T(290); M.in.rh_dPct = 800; tick(); run_s(1); CHK(!M.out.pad_pump);
	M.in.rh_dPct = 799; run_s(1); CHK(M.out.pad_pump);
	M.in.rh_valid = false; run_s(1); CHK(!M.out.pad_pump);
}

/* ---------------- HEATER ---------------- */
static void sc_heater_hysteresis(void)
{
	reset(); M.s.heater_enable = true; T(210); tick(); CHK(!M.out.heater);
	T(200); run_s(1); CHK(M.out.heater); T(225); run_s(1); CHK(M.out.heater);
	T(230); run_s(1); CHK(!M.out.heater); T(210); run_s(1); CHK(!M.out.heater);
}
static void sc_heater_pad_interlock(void)
{
	reset(); M.s.heater_enable = true; pad_cfg(); M.s.pad_airflow_delay_ms = 0; M.s.pad_dry_enable = true; M.s.pad_dry_min_temp_dC = 150;
	cycle_cfg(1, 100000, 0); T(190); M.in.rh_dPct = 300; tick(); run_s(1);
	CHK(M.out.pad_pump); CHK(!M.out.heater);
	M.in.rh_dPct = 600; run_s(1); CHK(!M.out.pad_pump); CHK(M.out.heater);
}
static void sc_heater_hw_fault(void)
{
	reset(); M.s.heater_enable = true; T(190); M.in.heater_hw_ok = false; tick();
	CHK(!M.out.heater); CHK(alm(CORE_ALM_HEATER_HW_FAULT));
	M.in.heater_hw_ok = true; run_s(1); CHK(M.out.heater); CHK(!alm(CORE_ALM_HEATER_HW_FAULT));
}
static void sc_heater_min_on_off(void)
{
	reset(); M.s.heater_enable = true; M.s.heater_min_on_ms = 20000; M.s.heater_min_off_ms = 30000;
	T(190); tick(); CHK(M.out.heater); T(240); run_s(10); CHK(M.out.heater); run_s(11); CHK(!M.out.heater);
	T(190); run_s(5); CHK(!M.out.heater); run_s(25); CHK(M.out.heater);
}
static void sc_heater_blocked_by_fan_count(void)
{
	reset(); M.s.heater_enable = true; cycle_cfg(3, 100000, 0); M.s.heater_max_fans = 1; T(190); tick(); CHK(!M.out.heater);
	M.s.heater_max_fans = 3; run_s(1); CHK(M.out.heater);
}
static void sc_heater_max_on(void)
{
	reset(); M.s.heater_enable = true; M.s.heater_max_on_ms = 20000; M.s.heater_min_off_ms = 10000; T(190); tick(); CHK(M.out.heater);
	run_s(19); CHK(M.out.heater); run_s(1); CHK(!M.out.heater); run_s(9); CHK(!M.out.heater); run_s(1); CHK(M.out.heater);
}
static void sc_heater_off_in_critical_phase(void)
{
	reset(); M.s.heater_enable = true; T(190); tick(); CHK(M.out.heater);
	T(390); run_s(1); CHK(!M.out.heater);
}

/* ---------------- LIGHTS ---------------- */
static void lt(unsigned m) { M.in.minute_of_day = (uint16_t)m; run_s(1); }
static void sc_lights_window(void)
{
	reset(); M.s.light_count = 1; M.s.light[0] = (core_light_win_t){360, 1200}; M.in.minute_of_day = 359; tick(); CHK(!M.out.light);
	lt(360); CHK(M.out.light); lt(1199); CHK(M.out.light); lt(1200); CHK(!M.out.light);
}
static void sc_lights_wrap_midnight(void)
{
	reset(); M.s.light_count = 1; M.s.light[0] = (core_light_win_t){1320, 360}; tick();
	lt(1400); CHK(M.out.light); lt(100); CHK(M.out.light); lt(359); CHK(M.out.light);
	lt(360); CHK(!M.out.light); lt(1319); CHK(!M.out.light); lt(1320); CHK(M.out.light);
}
static void sc_lights_two_windows(void)
{
	reset(); M.s.light_count = 2; M.s.light[0] = (core_light_win_t){360, 480}; M.s.light[1] = (core_light_win_t){1080, 1200}; tick();
	lt(400); CHK(M.out.light); lt(600); CHK(!M.out.light); lt(1100); CHK(M.out.light); lt(1300); CHK(!M.out.light);
}
static void sc_lights_time_invalid_holds(void)
{
	reset(); M.s.light_count = 1; M.s.light[0] = (core_light_win_t){360, 1200}; tick(); lt(400); CHK(M.out.light);
	M.in.time_valid = false; lt(1300); CHK(M.out.light);
	reset(); M.s.light_count = 1; M.s.light[0] = (core_light_win_t){360, 1200}; M.in.time_valid = false; tick(); CHK(!M.out.light);
}
static void sc_lights_none_configured(void) { reset(); tick(); lt(500); CHK(!M.out.light); }

/* ---------------- MISC ---------------- */
static void sc_invalid_settings_failsafe(void)
{
	reset(); M.s.pad_enable = M.s.heater_enable = true; M.s.fan_count = 0; T(150); tick();
	CHK(M.rc == CORE_ERR_SETTINGS); CHK(M.out.fan[0] && M.out.fan[7]); CHK(!M.out.pad_pump && !M.out.heater && !M.out.light);
	CHK(alm(CORE_ALM_BAD_SETTINGS));
	M.s.fan_count = 4; run_s(1); CHK(M.rc == CORE_OK); CHK(!alm(CORE_ALM_BAD_SETTINGS));
}
static void sc_null_args(void)
{
	reset(); CHK(core_tick(NULL, &M.in, &M.st, &M.out, 0) == CORE_ERR_ARG); CHK(core_tick(&M.s, NULL, &M.st, &M.out, 0) == CORE_ERR_ARG);
	CHK(core_tick(&M.s, &M.in, NULL, &M.out, 0) == CORE_ERR_ARG); CHK(core_tick(&M.s, &M.in, &M.st, NULL, 0) == CORE_ERR_ARG);
}
static void sc_ms_counter_wraparound(void)
{
	reset(); cycle_cfg(1, 10000, 20000); M.now = M.t0 = 0xFFFFFFFFu - 5000u; tick();
	for (unsigned sec = 0; sec < 90; sec++) { if (sec) run_s(1); CHK(M.out.fan[0] == ((sec % 30) < 10)); }
}
static void sc_mode_switch_resets(void)
{
	reset(); T(300); tick(); run_s(3); CHK(nf() == 4);
	cycle_cfg(4, 10000, 20000); M.s.cycle_hot_above_dC = 500; T(250); run_s(1); CHK(nf() == 4);   /* cycle restarted in ON */
	run_s(10); CHK(nf() == 0);
}


/* ================= FIX 2: 16 fans, per-fan installed / role / mode, stage groups, lead fan, light program ================= */
/* pf(): use the per-fan block, `slots` fan slots, all installed with the same role. Then fcfg()/ctl() edit single fans. */
static void pf(unsigned slots, core_fan_role_t role) { M.s.fan_count = (uint8_t)slots; M.s.fan_mode = role; core_settings_expand_fans(&M.s); }
static void fcfg(unsigned i, bool inst, core_fan_role_t role, core_fan_ctl_t c, unsigned grp)
{ M.s.fan_cfg[i].installed = inst; M.s.fan_cfg[i].role = role; M.s.fan_cfg[i].ctl = c; M.s.fan_cfg[i].group = (uint8_t)grp; }
static void ctl(unsigned i, core_fan_ctl_t c) { M.s.fan_cfg[i].ctl = c; }
static void cyc_set(uint32_t on, uint32_t off) { M.s.cycle_on_ms = on; M.s.cycle_off_ms = off; }
static void grp(unsigned i, unsigned g) { M.s.fan_cfg[i].group = (uint8_t)g; }

/* ---- 16 fans ---- */
static void sc_fan16_all_cycle(void)
{
	reset(); pf(16, CORE_FAN_CYCLE); cyc_set(10000, 20000); tick(); CHK(M.rc == 0); CHK(nf() == 16); CHK(M.out.fan[15]);
	CHK(M.out.fans_cycle == 16 && M.out.fans_temp == 0 && M.out.fans_installed == 16);
	run_s(15); CHK(nf() == 0); run_s(15); CHK(nf() == 16);
}
static void sc_fan16_temp_stages(void)
{
	reset(); pf(16, CORE_FAN_TEMP); M.s.critical_dC = 600; M.s.temp_step_dC = 5; T(250); tick(); run_s(2); CHK(nf() == 1);
	T(325); run_s(20); CHK(nf() == 16); CHK(M.out.fan[15] && M.out.fan[0]);
	T(240); run_s(20); CHK(nf() == 0);
}
static void sc_fan10_of_16_installed(void)
{
	reset(); pf(16, CORE_FAN_CYCLE); for (unsigned i = 10; i < 16; i++) M.s.fan_cfg[i].installed = false;
	cyc_set(10000, 20000); tick(); CHK(nf() == 10); CHK(M.out.fans_installed == 10);
	for (unsigned i = 0; i < 16; i++) CHK(M.out.fan[i] == (i < 10));
	T(380); run_s(1); CHK(M.out.phase == CORE_PHASE_CRITICAL); CHK(nf() == 10); CHK(!M.out.fan[10] && !M.out.fan[15]);   /* not installed = ignored even in CRITICAL */
}
static void sc_noncontiguous_installed(void)
{
	reset(); pf(4, CORE_FAN_TEMP); M.s.fan_cfg[1].installed = false; M.s.fan_cfg[3].installed = false;
	T(260); tick(); run_s(3); CHK(nf() == 2); CHK(M.out.fan[0] && !M.out.fan[1] && M.out.fan[2] && !M.out.fan[3]);
}
static void sc_slots_beyond_fan_count_ignored(void)
{
	reset(); pf(3, CORE_FAN_CYCLE); M.s.fan_cfg[5].installed = true; cyc_set(100000, 0); tick();
	CHK(nf() == 3); CHK(!M.out.fan[5]); CHK(M.out.fans_installed == 3);
}

/* ---- roles ---- */
static void sc_zero_temp_fans_reported(void)
{
	reset(); pf(3, CORE_FAN_CYCLE); cyc_set(100000, 0); tick(); CHK(M.rc == 0);
	CHK(M.out.fans_temp == 0 && M.out.fans_cycle == 3 && M.out.fans_installed == 3);   /* website shows the warning from fans_temp == 0 */
	T(300); run_s(5); CHK(nf() == 3);
}
static void sc_zero_cycle_fans(void)
{
	reset(); pf(4, CORE_FAN_TEMP); T(240); tick(); CHK(M.out.fans_cycle == 0 && M.out.fans_temp == 4 && nf() == 0);
	run_s(100); CHK(nf() == 0);                                    /* no cycle timer starts any fan */
}
static void sc_mixed_roles(void)
{
	reset(); pf(4, CORE_FAN_TEMP); fcfg(0, true, CORE_FAN_CYCLE, CORE_CTL_AUTO, 0); fcfg(1, true, CORE_FAN_CYCLE, CORE_CTL_AUTO, 0);
	cyc_set(10000, 20000); T(240); tick(); CHK(nf() == 2 && M.out.fan[0] && M.out.fan[1] && !M.out.fan[2] && !M.out.fan[3]);
	run_s(15); CHK(nf() == 0);                                     /* CYCLE fans in their OFF phase, TEMP fans below target */
	T(255); run_s(1); CHK(nf() == 1 && M.out.fan[2] && !M.out.fan[3]);
	T(270); run_s(3); CHK(M.out.fan[2] && M.out.fan[3] && !M.out.fan[0] && !M.out.fan[1]);   /* TEMP stages never touch CYCLE fans */
	T(285); run_s(1); CHK(nf() == 4);                              /* hot override wakes the CYCLE fans */
}
static void sc_hot_override_only_cycle_fans(void)
{
	reset(); pf(4, CORE_FAN_TEMP); fcfg(0, true, CORE_FAN_CYCLE, CORE_CTL_AUTO, 0); fcfg(1, true, CORE_FAN_CYCLE, CORE_CTL_AUTO, 0);
	cyc_set(10000, 20000); M.s.temp_step_dC = 100; T(240); tick(); run_s(15); CHK(nf() == 0);
	T(282); run_s(2); CHK(M.out.fan[0] && M.out.fan[1]);          /* forced ON */
	CHK(M.out.fan[2]); CHK(!M.out.fan[3]);                         /* TEMP fans follow their own stage: stage 2 needs 350 */
}
static void sc_cycle_stagger_installed_only(void)
{
	reset(); pf(4, CORE_FAN_CYCLE); M.s.fan_cfg[1].installed = false; cyc_set(10000, 20000); M.s.cycle_stagger_ms = 2000; tick();
	CHK(M.out.fan[0] && !M.out.fan[1] && !M.out.fan[2] && !M.out.fan[3]);
	run_s(2); CHK(M.out.fan[2] && !M.out.fan[3]); run_s(2); CHK(M.out.fan[3]); CHK(!M.out.fan[1]);
}
static void sc_role_change_restarts_cycle(void)
{
	reset(); pf(2, CORE_FAN_TEMP); T(240); tick(); CHK(nf() == 0);
	M.s.fan_cfg[0].role = CORE_FAN_CYCLE; cyc_set(10000, 20000); run_s(1); CHK(M.out.fan[0]);   /* cycle restarts in ON */
	run_s(9); CHK(M.out.fan[0]); run_s(1); CHK(!M.out.fan[0]);
}
static void sc_rh_influence_needs_temp_fan(void)
{
	reset(); pf(3, CORE_FAN_CYCLE); M.s.rh_enable = true; M.in.rh_dPct = 750; cyc_set(100000, 0); tick(); run_s(1);
	CHK(M.out.eff_target_dC == 250);                               /* no TEMP fan: nothing to shift */
	M.s.fan_cfg[2].role = CORE_FAN_TEMP; run_s(1); CHK(M.out.eff_target_dC == 230);
}

/* ---- MANUAL fans ---- */
static void sc_manual_on_excluded_from_cycle(void)
{
	reset(); pf(3, CORE_FAN_CYCLE); cyc_set(10000, 20000); ctl(1, CORE_CTL_MANUAL_ON); tick(); CHK(nf() == 3);
	run_s(15); CHK(nf() == 1 && M.out.fan[1]); run_s(15); CHK(nf() == 3);
}
static void sc_manual_off_stays_off_in_cycle(void)
{
	reset(); pf(3, CORE_FAN_CYCLE); cyc_set(10000, 20000); ctl(0, CORE_CTL_MANUAL_OFF); tick();
	CHK(!M.out.fan[0] && M.out.fan[1] && M.out.fan[2]); run_s(30); CHK(!M.out.fan[0]); run_s(30); CHK(!M.out.fan[0]);
}
static void sc_manual_off_excluded_from_temp_stages(void)
{
	reset(); pf(4, CORE_FAN_TEMP); ctl(0, CORE_CTL_MANUAL_OFF); T(250); tick(); CHK(nf() == 1 && !M.out.fan[0] && M.out.fan[1]);
	T(280); run_s(5); CHK(nf() == 3 && !M.out.fan[0] && M.out.fan[1] && M.out.fan[2] && M.out.fan[3]);   /* only 3 stages exist */
}
static void sc_manual_on_in_temp_mode_and_release(void)
{
	reset(); pf(4, CORE_FAN_TEMP); ctl(0, CORE_CTL_MANUAL_ON); T(240); tick(); run_s(3); CHK(nf() == 1 && M.out.fan[0]);
	ctl(0, CORE_CTL_AUTO); run_s(1); CHK(nf() == 0);               /* back to AUTO: below target, so OFF */
}
static void sc_manual_toggle_keeps_cycle_phase(void)
{
	reset(); pf(2, CORE_FAN_CYCLE); cyc_set(10000, 20000); tick(); run_s(15); CHK(nf() == 0);
	ctl(0, CORE_CTL_MANUAL_ON); run_s(1); CHK(M.out.fan[0] && !M.out.fan[1]);
	ctl(0, CORE_CTL_AUTO); run_s(1); CHK(!M.out.fan[0] && !M.out.fan[1]);   /* timer was NOT restarted */
	run_s(13); CHK(nf() == 2);                                     /* next ON phase at t=30 */
}
static void sc_hot_override_skips_manual_cycle_fan(void)
{
	reset(); pf(3, CORE_FAN_CYCLE); cyc_set(10000, 20000); ctl(0, CORE_CTL_MANUAL_OFF); tick(); run_s(15); CHK(nf() == 0);
	T(290); run_s(1); CHK(!M.out.fan[0] && M.out.fan[1] && M.out.fan[2]);
}
static void sc_hot_override_fan_limit_counts_auto_only(void)
{
	reset(); pf(3, CORE_FAN_CYCLE); cyc_set(10000, 20000); ctl(0, CORE_CTL_MANUAL_OFF); M.s.cycle_hot_fans = 1; tick(); run_s(15);
	T(290); run_s(1); CHK(nf() == 1 && M.out.fan[1] && !M.out.fan[2]);
}
static void sc_critical_overrides_manual_and_skips_uninstalled(void)
{
	reset(); pf(6, CORE_FAN_TEMP); ctl(0, CORE_CTL_MANUAL_OFF); M.s.fan_cfg[4].installed = false; M.s.fan_cfg[5].installed = false;
	T(380); tick(); run_s(1); CHK(M.out.phase == CORE_PHASE_CRITICAL);
	CHK(nf() == 4 && M.out.fan[0] && M.out.fan[3] && !M.out.fan[4] && !M.out.fan[5]);
	T(350); run_s(1); CHK(M.out.phase == CORE_PHASE_NORMAL); CHK(!M.out.fan[0]);   /* MANUAL_OFF holds again once the heat is gone */
}
static void sc_sensor_lost_fallback_mixed(void)
{
	reset(); pf(4, CORE_FAN_TEMP); fcfg(0, true, CORE_FAN_TEMP, CORE_CTL_MANUAL_OFF, 0); fcfg(1, true, CORE_FAN_CYCLE, CORE_CTL_AUTO, 0);
	fcfg(2, true, CORE_FAN_TEMP, CORE_CTL_AUTO, 0); fcfg(3, false, CORE_FAN_TEMP, CORE_CTL_AUTO, 0); cyc_set(10000, 20000);
	T(240); tick(); lose(); run_s(61); CHK(M.out.phase == CORE_PHASE_SENSOR_LOST);
	CHK(nf() == 2 && M.out.fan[1] && M.out.fan[2] && !M.out.fan[0] && !M.out.fan[3]);   /* all installed AUTO fans use the fallback pattern */
	run_s(20); CHK(nf() == 0 && !M.out.fan[0]);                    /* its OFF phase; MANUAL_OFF never starts */
}
static void sc_pad_airflow_from_manual_fan(void)
{
	reset(); pf(2, CORE_FAN_TEMP); ctl(0, CORE_CTL_MANUAL_ON); M.s.pad_enable = true; M.s.pad_airflow_delay_ms = 0;
	M.s.pad_dry_enable = true; T(240); M.in.rh_dPct = 350; tick(); run_s(1); CHK(nf() == 1); CHK(M.out.pad_pump);
	ctl(0, CORE_CTL_MANUAL_OFF); run_s(1); CHK(nf() == 0); CHK(!M.out.pad_pump);
}
static void sc_heater_interlock_counts_manual_fans(void)
{
	reset(); pf(2, CORE_FAN_TEMP); M.s.heater_enable = true; M.s.heater_max_fans = 1; ctl(0, CORE_CTL_MANUAL_ON); ctl(1, CORE_CTL_MANUAL_ON);
	T(190); tick(); run_s(1); CHK(nf() == 2); CHK(!M.out.heater);
	ctl(1, CORE_CTL_MANUAL_OFF); run_s(1); CHK(nf() == 1); CHK(M.out.heater);
}

/* ---- stage groups ---- */
static void sc_stage_group_together(void)
{
	reset(); pf(4, CORE_FAN_TEMP); grp(0, 1); grp(1, 1); grp(2, 2); grp(3, 2);
	T(250); tick(); run_s(2); CHK(nf() == 2 && M.out.fan[0] && M.out.fan[1] && !M.out.fan[2]);
	T(260); run_s(2); CHK(nf() == 4);
	T(254); run_s(2); CHK(nf() == 2 && M.out.fan[0] && M.out.fan[1]);
}
static void sc_stage_group_mixed_with_ungrouped(void)
{
	reset(); pf(4, CORE_FAN_TEMP); grp(1, 1); grp(2, 1);          /* units: [F1] [F2+F3] [F4] */
	T(250); tick(); run_s(2); CHK(nf() == 1 && M.out.fan[0]);
	T(260); run_s(2); CHK(nf() == 3 && !M.out.fan[3]); T(270); run_s(2); CHK(nf() == 4);
}
static void sc_stage_group_rotation(void)
{
	reset(); pf(4, CORE_FAN_TEMP); grp(0, 1); grp(1, 1); grp(2, 2); grp(3, 2); M.s.temp_rotate = true;
	T(250); tick(); run_s(2); CHK(M.out.fan[0] && M.out.fan[1] && !M.out.fan[2]);
	T(200); run_s(3); CHK(nf() == 0);
	T(250); run_s(2); CHK(M.out.fan[2] && M.out.fan[3] && !M.out.fan[0] && !M.out.fan[1]);   /* the lead moved by one UNIT */
}
static void sc_stage_group_manual_member_leaves_group(void)
{
	reset(); pf(4, CORE_FAN_TEMP); grp(0, 1); grp(1, 1); grp(2, 2); grp(3, 2); ctl(1, CORE_CTL_MANUAL_OFF);
	T(250); tick(); run_s(2); CHK(M.out.fan[0] && !M.out.fan[1] && !M.out.fan[2]);   /* group 1 now holds F1 only */
	T(260); run_s(2); CHK(M.out.fan[0] && !M.out.fan[1] && M.out.fan[2] && M.out.fan[3]);
}

/* ---- lead fan setter ---- */
static void sc_lead_fan_setter_before_first_tick(void)
{
	reset(); core_set_lead_fan(&M.st, 2); T(250); tick(); CHK(nf() == 1 && M.out.fan[2]); CHK(core_get_lead_fan(&M.st) == 2);
}
static void sc_lead_fan_setter_skips_non_temp(void)
{
	reset(); pf(4, CORE_FAN_TEMP); fcfg(1, true, CORE_FAN_CYCLE, CORE_CTL_AUTO, 0); cyc_set(100000, 0);
	core_set_lead_fan(&M.st, 1); T(250); tick(); CHK(M.out.fan[1]); CHK(M.out.fan[2] && !M.out.fan[0] && !M.out.fan[3]);
}
static void sc_lead_fan_getter_follows_rotation(void)
{
	reset(); M.s.fan_count = 3; M.s.temp_rotate = true; T(250); tick(); CHK(core_get_lead_fan(&M.st) == 0);
	T(200); run_s(2); CHK(core_get_lead_fan(&M.st) == 1);
}
static void sc_lead_fan_kept_over_bad_settings(void)
{
	reset(); core_set_lead_fan(&M.st, 2); T(250); tick(); CHK(M.out.fan[2]);
	M.s.critical_dC = M.s.target_dC; run_s(1); CHK(M.rc == CORE_ERR_SETTINGS);
	M.s.critical_dC = 380; T(200); run_s(1); T(250); run_s(1); CHK(M.rc == 0 && nf() == 1 && M.out.fan[2]);
}

/* ---- light program by flock day ---- */
static void sc_light_prog_by_day(void)
{
	reset(); M.s.light_prog_count = 3;
	M.s.light_prog[0] = (core_light_prog_t){0, 0, 1380}; M.s.light_prog[1] = (core_light_prog_t){7, 360, 1200}; M.s.light_prog[2] = (core_light_prog_t){28, 420, 1080};
	M.in.age_days = 3; M.in.minute_of_day = 1300; tick(); CHK(M.out.light);                  /* day 3: 23 h light */
	M.in.age_days = 8; run_s(1); CHK(!M.out.light); lt(400); CHK(M.out.light);                /* day 8: 06:00-20:00 */
	M.in.age_days = 30; lt(1000); CHK(M.out.light); lt(1100); CHK(!M.out.light); lt(400); CHK(!M.out.light);
	M.in.age_days = 7; lt(361); CHK(M.out.light);                                              /* from_day is inclusive */
}
static void sc_light_prog_several_windows_per_day(void)
{
	reset(); M.s.light_prog_count = 2; M.s.light_prog[0] = (core_light_prog_t){0, 360, 480}; M.s.light_prog[1] = (core_light_prog_t){0, 1080, 1200};
	M.in.age_days = 2; M.in.minute_of_day = 400; tick(); CHK(M.out.light); lt(600); CHK(!M.out.light); lt(1100); CHK(M.out.light);
}
static void sc_light_prog_before_first_row(void)
{
	reset(); M.s.light_prog_count = 1; M.s.light_prog[0] = (core_light_prog_t){5, 360, 1200};
	M.in.age_days = 2; M.in.minute_of_day = 400; tick(); CHK(M.out.light);                    /* before the first row: first row applies */
	lt(1300); CHK(!M.out.light);
}
static void sc_light_prog_replaces_windows(void)
{
	reset(); M.s.light_count = 1; M.s.light[0] = (core_light_win_t){0, 1000};
	M.s.light_prog_count = 1; M.s.light_prog[0] = (core_light_prog_t){0, 1100, 1200};
	M.in.minute_of_day = 500; tick(); CHK(!M.out.light); lt(1150); CHK(M.out.light);
}
static void sc_light_prog_wrap_midnight_and_time_invalid(void)
{
	reset(); M.s.light_prog_count = 1; M.s.light_prog[0] = (core_light_prog_t){0, 1320, 360};
	M.in.minute_of_day = 100; tick(); CHK(M.out.light); lt(700); CHK(!M.out.light);
	lt(1400); CHK(M.out.light); M.in.time_valid = false; lt(700); CHK(M.out.light);            /* clock invalid: hold */
}

/* ---- validation, fail-safe, helper ---- */
static void sc_light_prog_validation(void)
{
	reset(); M.s.light_prog_count = 2; M.s.light_prog[0] = (core_light_prog_t){10, 0, 100}; M.s.light_prog[1] = (core_light_prog_t){5, 0, 100};
	tick(); CHK(M.rc == CORE_ERR_SETTINGS);                                                    /* not sorted */
	reset(); M.s.light_prog_count = 1; M.s.light_prog[0] = (core_light_prog_t){0, 1440, 100}; tick(); CHK(M.rc == CORE_ERR_SETTINGS);
	reset(); M.s.light_prog_count = CORE_MAX_LIGHT_PROG + 1; tick(); CHK(M.rc == CORE_ERR_SETTINGS);
}
static void sc_fan_cfg_validation(void)
{
	reset(); pf(3, CORE_FAN_TEMP); for (unsigned i = 0; i < 3; i++) M.s.fan_cfg[i].installed = false;
	tick(); CHK(M.rc == CORE_ERR_SETTINGS); CHK(alm(CORE_ALM_BAD_SETTINGS));                    /* no fan installed at all */
	reset(); pf(3, CORE_FAN_TEMP); M.s.fan_cfg[1].role = (core_fan_role_t)7; tick(); CHK(M.rc == CORE_ERR_SETTINGS);
	reset(); pf(3, CORE_FAN_TEMP); M.s.fan_cfg[1].ctl = (core_fan_ctl_t)9; tick(); CHK(M.rc == CORE_ERR_SETTINGS);
	reset(); pf(3, CORE_FAN_TEMP); M.s.fan_cfg[2].group = CORE_MAX_STAGE_GROUP + 1; tick(); CHK(M.rc == CORE_ERR_SETTINGS);
	reset(); pf(3, CORE_FAN_TEMP); M.s.fan_cfg[2].group = CORE_MAX_STAGE_GROUP; tick(); CHK(M.rc == CORE_OK);
	reset(); M.s.fan_count = CORE_MAX_FANS + 1; tick(); CHK(M.rc == CORE_ERR_SETTINGS);
	reset(); pf(16, CORE_FAN_TEMP); tick(); CHK(M.rc == CORE_OK);
}
static void sc_failsafe_installed_only(void)
{
	reset(); pf(6, CORE_FAN_TEMP); M.s.fan_cfg[4].installed = false; M.s.fan_cfg[5].installed = false; M.s.critical_dC = M.s.target_dC; tick();
	CHK(M.rc == CORE_ERR_SETTINGS); CHK(M.out.fan[0] && M.out.fan[3] && !M.out.fan[4] && !M.out.fan[5]); CHK(M.out.fans_on == 4);
}
static void sc_failsafe_all_16_when_count_bad(void)
{
	reset(); M.s.fan_count = 17; tick(); CHK(M.rc == CORE_ERR_SETTINGS); CHK(M.out.fan[15]); CHK(M.out.fans_on == 16);
}
static void sc_expand_helper(void)
{
	reset(); M.s.fan_count = 3; M.s.fan_mode = CORE_FAN_CYCLE; core_settings_expand_fans(&M.s);
	CHK(M.s.use_fan_cfg); CHK(M.s.fan_cfg[0].installed && M.s.fan_cfg[2].installed && !M.s.fan_cfg[3].installed && !M.s.fan_cfg[15].installed);
	CHK(M.s.fan_cfg[1].role == CORE_FAN_CYCLE && M.s.fan_cfg[1].ctl == CORE_CTL_AUTO && M.s.fan_cfg[1].group == 0);
	CHK(core_settings_validate(&M.s) == CORE_OK);
}
static void sc_legacy_and_expanded_agree(void)
{
	/* the same TEMP run with the legacy fields and with the expanded per-fan block must give the same outputs */
	static const int temps[] = { 240, 250, 262, 275, 255, 244, 300, 230 };
	bool legacy[8][CORE_MAX_FANS];
	reset(); M.s.fan_count = 5; tick();
	for (unsigned k = 0; k < 8; k++) { T(temps[k]); run_s(4); memcpy(legacy[k], M.out.fan, sizeof legacy[k]); }
	reset(); M.s.fan_count = 5; core_settings_expand_fans(&M.s); tick();
	for (unsigned k = 0; k < 8; k++) { T(temps[k]); run_s(4); CHK(memcmp(legacy[k], M.out.fan, sizeof legacy[k]) == 0); }
}

typedef struct { const char *name; void (*fn)(void); } scn_t;
#define S(x) { #x, sc_##x }
static const scn_t SC[] = {
	S(cycle_starts_on), S(cycle_timing), S(cycle_stagger), S(cycle_restart_on_xy_change), S(cycle_hot_override),
	S(cycle_hot_release_restarts_on),
	S(temp_below_target_off), S(temp_one_by_one), S(temp_hysteresis), S(temp_min_on), S(temp_min_off), S(temp_start_delay),
	S(temp_rotation), S(temp_rotation_timed), S(temp_age_curve), S(temp_rh_influence),
	S(critical_all_on_override), S(critical_in_cycle_off_phase), S(critical_clear_hysteresis), S(critical_pad_forced_continuous),
	S(sensor_brief_dropout_holds), S(sensor_lost_fallback_pattern), S(sensor_recovery_debounced), S(sensor_lost_heater_pad_off),
	S(fanfail_raised_when_rising), S(fanfail_not_raised_flat_or_falling), S(fanfail_clears), S(fanfail_ignored_below_target),
	S(pad_hot_needs_airflow_delay), S(pad_blocked_without_airflow), S(pad_dry_case), S(pad_dry_min_temp), S(pad_pulse_mode), S(pad_sump_float), S(pad_absolute_temp_limit), S(pad_rh_block_limit),
	S(heater_hysteresis), S(heater_pad_interlock), S(heater_hw_fault), S(heater_min_on_off), S(heater_blocked_by_fan_count),
	S(heater_max_on), S(heater_off_in_critical_phase),
	S(lights_window), S(lights_wrap_midnight), S(lights_two_windows), S(lights_time_invalid_holds), S(lights_none_configured),
	S(invalid_settings_failsafe), S(null_args), S(ms_counter_wraparound), S(mode_switch_resets),
	/* Fix 2 */
	S(fan16_all_cycle),
	S(fan16_temp_stages),
	S(fan10_of_16_installed),
	S(noncontiguous_installed),
	S(slots_beyond_fan_count_ignored),
	S(zero_temp_fans_reported),
	S(zero_cycle_fans),
	S(mixed_roles),
	S(hot_override_only_cycle_fans),
	S(cycle_stagger_installed_only),
	S(role_change_restarts_cycle),
	S(rh_influence_needs_temp_fan),
	S(manual_on_excluded_from_cycle),
	S(manual_off_stays_off_in_cycle),
	S(manual_off_excluded_from_temp_stages),
	S(manual_on_in_temp_mode_and_release),
	S(manual_toggle_keeps_cycle_phase),
	S(hot_override_skips_manual_cycle_fan),
	S(hot_override_fan_limit_counts_auto_only),
	S(critical_overrides_manual_and_skips_uninstalled),
	S(sensor_lost_fallback_mixed),
	S(pad_airflow_from_manual_fan),
	S(heater_interlock_counts_manual_fans),
	S(stage_group_together),
	S(stage_group_mixed_with_ungrouped),
	S(stage_group_rotation),
	S(stage_group_manual_member_leaves_group),
	S(lead_fan_setter_before_first_tick),
	S(lead_fan_setter_skips_non_temp),
	S(lead_fan_getter_follows_rotation),
	S(lead_fan_kept_over_bad_settings),
	S(light_prog_by_day),
	S(light_prog_several_windows_per_day),
	S(light_prog_before_first_row),
	S(light_prog_replaces_windows),
	S(light_prog_wrap_midnight_and_time_invalid),
	S(light_prog_validation),
	S(fan_cfg_validation),
	S(failsafe_installed_only),
	S(failsafe_all_16_when_count_bad),
	S(expand_helper),
	S(legacy_and_expanded_agree),
};

int main(int argc, char **argv)
{
	const char *filter = NULL; unsigned pass = 0, fail = 0, ran = 0;
	for (int i = 1; i < argc; i++) { if (!strcmp(argv[i], "-v")) g_verbose = 1; else filter = argv[i]; }
	for (unsigned i = 0; i < sizeof SC / sizeof SC[0]; i++) {
		if (filter && !strstr(SC[i].name, filter)) continue;
		g_fail = 0; SC[i].fn(); ran++;
		if (g_fail) { printf("FAIL  %s  (%d check%s)\n", SC[i].name, g_fail, g_fail > 1 ? "s" : ""); fail++; }
		else { printf("PASS  %s\n", SC[i].name); pass++; }
	}
	printf("\n%u scenarios: %u PASS, %u FAIL\n", ran, pass, fail);
	return fail ? 1 : 0;
}

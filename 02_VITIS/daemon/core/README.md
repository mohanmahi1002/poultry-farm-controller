# daemon/core + daemon/tests (Task 4)

Pure C11 control library. No OS, hardware, clock or malloc calls. One entry point:
`core_tick(settings*, inputs*, state*, outputs*, now_ms)`. Call it e.g. once per second.

**Written without the Shared Contract (not provided).** Field names, units (0.1 degC, 0.1 %RH, ms) and the
decision order (top of `core/core.h`) are my assumptions. Map them to the contract in the daemon glue, or tell
me the differences and I will adapt.

## Run tests
PC:     `make test`   (or: `gcc -std=c11 core/core.c tests/test_core.c -o test_core && ./test_core`)
Board:  `make CC=arm-linux-gnueabihf-gcc LDFLAGS=-static`, copy `build/test_core` to the board, run it in PuTTY.
Options: `./test_core -v` (show every failed check), `./test_core pad_` (only names containing "pad_").
Exit code is 0 only if every scenario passes. 92 scenarios (50 original + 42 from Fix 2), each prints PASS or FAIL.

## Behaviour notes / assumptions
- CYCLE: every fan starts ON; stagger delays fan i by i*stagger; any change of X, Y, stagger or fan count restarts the cycle in ON.
  Hot override (T >= target + cycle_hot_above) forces fans ON; on release the cycle restarts in ON.
- TEMP: fan k+1 on at target + k*step, off at that minus hysteresis; one stage per start delay; per-fan min on/off;
  lead-fan rotation when all fans stop (optional timed rotation); RH above threshold shifts the target down.
- Critical heat: all fans ON immediately (ignores delays/min times), pad forced ON continuously (if sump ok + airflow), heater off.
- Sensor: a dropout shorter than sensor_lost_ms holds outputs (heater drops at once); after that the fallback ON/OFF pattern runs,
  pad and heater off; recovery needs sensor_recover_ms of valid readings.
- Fan-failure suspicion: fans on, T >= target, temp rose >= ff_rise over a full window. Heuristic; false positives possible
  when cooling is simply undersized. In CYCLE mode it only evaluates while fans stay ON (e.g. during hot override).
- Pad: HOT (T >= target+x) or DRY (RH low and T above a minimum) demand; needs >= pad_min_fans ON for pad_airflow_delay;
  sump float debounced; pulse mode when both pulse times > 0.
- Heater interlocks: valid sensor, phase NORMAL, HW ok, pad off, fans on <= heater_max_fans, min on/off, optional max on.
- Invalid settings: `core_tick` returns CORE_ERR_SETTINGS and sets fail-safe outputs (all fans ON, rest OFF).
- Lights: minute-of-day windows (wrap past midnight ok); if time is invalid the last state is held.

## Fix 2: 16 fans, per-fan installed / role / mode (what changed)
Read the "FAN MODEL" block at the top of `core.h` first. Short version:
- `CORE_MAX_FANS` is now **16**. `fan_count` = number of fan slots (F01 = slot 0) the daemon drives.
- **Legacy settings still work unchanged** (`use_fan_cfg = false`): all slots installed, role = `fan_mode`, all AUTO. All 50 old scenarios pass untouched.
- **Per-fan block** (`use_fan_cfg = true`): `fan_cfg[i] = { installed, role CYCLE|TEMP, ctl AUTO|MANUAL_ON|MANUAL_OFF, group 0..8 }`.
  `core_settings_expand_fans()` fills it from the legacy fields (starting point for the settings layer).
- **Not installed** = ignored entirely (always OFF, even in CRITICAL, not counted). **MANUAL** fans are held ON/OFF and sit outside every
  timer and TEMP stage; only CRITICAL heat overrides them. (The manual expiry timer stays in the daemon.)
- **CYCLE fans** share one X/Y timer; stagger is by rank among the installed CYCLE fans. Switching a fan MANUAL <-> AUTO does not restart the timer.
  Changing installed / role / group restarts it in ON (like changing X/Y).
- **Hot override** forces only CYCLE + AUTO fans ON (`cycle_hot_fans` counts those fans only). TEMP fans never get forced by it.
- **TEMP fans** stage among TEMP + AUTO fans only. `group 0` = one fan per stage. `group g > 0` = all fans with the same g start and stop together;
  the stage sits where the group's lowest slot is. Rotation moves the lead by one stage.
- **Sensor lost**: every installed AUTO fan (both roles) follows the fallback pattern; MANUAL fans keep their hold. (Same as before for the legacy case.)
- **Zero TEMP fans is legal**; the output `fans_temp == 0` is what the website uses for its warning. `fans_installed`, `fans_cycle` also reported.
- **Lead fan**: `core_set_lead_fan(st, slot)` before the first tick restores the saved lead after a reboot; `core_get_lead_fan(st)` is what to save.
  It is a SLOT number (0 = F01); if that slot is not a TEMP stage the next stage is the lead. Kept over a bad-settings episode.
- **Lights by flock day**: `light_prog[]{from_day,on_min,off_min}` (sorted by from_day). The rows with the highest `from_day <= age_days` are used;
  several rows with the same from_day = several windows that day. Before the first row the first row applies. If `light_prog_count > 0` it replaces `light[]`.
- **Validation**: installed fans = 0, bad role / ctl, group > 8, bad light program, fan_count > 16 are all CORE_ERR_SETTINGS (fail-safe: installed fans ON + BAD_SETTINGS alarm).
- **Fail-safe** now turns ON the installed fans (or every slot when the per-fan block cannot be trusted), not a fixed 8.
- Not done here (later fixes): the settings file does not store `fan_cfg` / `light_prog` yet (Fix 3); per-fan `offset_c` and a global `start_offset_c`
  from contract E are not in the core; the fan-failure heuristic is unchanged.

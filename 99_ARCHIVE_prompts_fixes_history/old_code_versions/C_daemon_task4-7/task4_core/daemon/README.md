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
Exit code is 0 only if every scenario passes. 50 scenarios, each prints PASS or FAIL.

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

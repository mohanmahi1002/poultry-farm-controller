# CHANGES in this zip (Fix 5c: power / ATS module wired into the tick)

On top of Fix 5b. Paths under `code/3_DEVICE_board/daemon/`. `core/`, `storage/`, `modules/` were NOT changed.

## New
- `main/power_wire.c`, `main/power_wire.h` (config, boot sync, staggered-restart gate, 3 power alarms, names)
- `CHANGES_FIX5c.md` (this file)

## Edited
- `hal/io.c`, `hal/io.h` (**HAL, small and additive**): output channel option `"hold": true`. A held output is NOT driven to its safe level on open, on `io_all_safe` and on `io_close`; it keeps its last value. Sim: `"init"` gives its starting level. sysfs: an already-exported pin whose direction is `out` is not re-initialised (writing "out" would set it low). New function `io_is_hold()`. Channels without `hold` behave exactly as before.
- `hal/hal_test.c` (+1 test `io_hold`: sim + sysfs fake; HAL 10 -> 11)
- `main/hal_glue.c`, `main/hal_glue.h`: 5 new channel names (`eb_contactor gen_contactor gen_start eb_sense gen_sense`, config keys `channels.*`), `glue_power_present`, `glue_read_power`, `glue_read_contactors`, `glue_write_power`; startup check: all 5 or none, the 3 outputs must have `"hold":true`.
- `main/daemon.c`: power in the tick (see below), events, extra output bits in the log mask, status dump buffer 2048.
- `main/alarm_wire.c/.h`: 6 -> 9 alarm channels (`gen_start_fail`, `ats_fault` CRITICAL; `grid_fail` WARNING).
- `main/status.c`, `main/status.h`: `power{...}` block, 3 new alarm names.
- `main/main.mk` (builds `modules/power.c`, `power_wire.c`)
- `main/sim/io_map.json` (+ 5 power channels)
- `main/tests/test_main.c` (+30 checks, 131 total)
- `main/run_sim.md` (power channels), `http/API.md` (state keys), `http/tests/test_http.sh` (state has `power`)
- `FIX_PROGRESS.md`, `README_START_HERE.md`

Run: `cd code/3_DEVICE_board/daemon && make test-all`

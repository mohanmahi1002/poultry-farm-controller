# CHANGES in this zip (Fix 5b: alarm module wired into the tick)

On top of Fix 5a. Paths under `code/3_DEVICE_board/daemon/`. `core/`, `storage/`, `hal/`, `modules/` were NOT changed.

## New
- `main/alarm_wire.c`, `main/alarm_wire.h`
- `CHANGES_FIX5b.md` (this file)

## Edited
- `main/daemon.c` (aw_tick + glue_write_alarm in the tick; events from the module; old acked mask removed)
- `main/hal_glue.c`, `main/hal_glue.h` (buzzer / alarm_relay channels, `glue_write_alarm`)
- `main/status.c`, `main/status.h` (`buzzer{on,muted}`, `alarm_relay`)
- `main/main.mk` (builds `modules/alarms.c`, `alarm_wire.c`)
- `main/sim/io_map.json` (+ buzzer, alarm_relay)
- `main/tests/test_main.c` (+13 checks, 101 total)
- `http/tests/test_http.sh` (state keys), `http/API.md` (one sentence)
- `FIX_PROGRESS.md`

Run: `cd code/3_DEVICE_board/daemon && make test-all`

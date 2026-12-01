# CHANGES in this zip (Fix 5d: feed module wired into the tick)

On top of Fix 5c. Paths under `code/3_DEVICE_board/daemon/`. `core/`, `storage/`, `hal/`, `modules/` were NOT changed.

## New
- `main/feed_wire.c`, `main/feed_wire.h`: config (all timings are decisions, see below), input mapping, event detection, 2 alarm bits, names.
- `CHANGES_FIX5d.md` (this file)

## Edited
- `main/daemon.c`: feed in the tick (see order below), `feed_events()`, log mask bits 21 FEED_M1 / 22 FEED_M4, status fill, `fw_alarm_bits` OR-ed into the alarm flags.
- `main/hal_glue.c`, `main/hal_glue.h`: 6 new channel names (`feed_m1 feed_m4 hopper_high hopper_low eol_pan feed_overload`, config keys `channels.*`), `glue_feed_present`, `glue_read_feed`, `glue_write_feed`; startup check: all 6 or none, M1/M4 must be outputs WITHOUT `hold`, the 4 sensors must be inputs.
- `main/power_wire.c`, `main/power_wire.h`: one new function `pw_feed_blocked()` (true while the ATS is not in plain GRID, or the staggered restart is running).
- `main/alarm_wire.c`, `main/alarm_wire.h`: 9 -> 11 alarm channels: `feed_fail` (bit 9, WARNING), `feed_sensor` (bit 10, WARNING, must last 10 s).
- `main/status.c`, `main/status.h`: `feed{...}` block, 2 alarm names.
- `main/main.mk` (builds `modules/feed.c`, `feed_wire.c`)
- `main/sim/io_map.json` (+ 6 feed channels)
- `main/tests/test_main.c` (+41 checks, 172 total)
- `main/run_sim.md` (feed channels), `http/API.md` (state keys, event codes), `http/tests/test_http.sh` (state has `feed`)
- `FIX_PROGRESS.md`, `README_START_HERE.md`

## Tick order now
read inputs -> command queue -> power read/boot sync/`pw_tick` -> **feed read + `fw_tick`** -> core -> manual/safety resolve -> staggered-restart gate -> write fans/pad/heater/light -> **write feed M1/M4** (only if the fan write worked) -> write contactors + gen_start -> power + feed alarm bits -> alarm module -> events -> state.

Run: `cd code/3_DEVICE_board/daemon && make test-all`

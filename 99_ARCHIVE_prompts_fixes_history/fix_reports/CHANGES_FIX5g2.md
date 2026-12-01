# CHANGES in this zip (Fix 5g-2: sync_clock)

On top of Fix 5g-1. Paths under `code/3_DEVICE_board/daemon/`. `core/`, `storage/`, `modules/`, `hal/` were NOT changed.

## Edited
- `main/daemon_api.h`: new command `CMD_SYNC_CLOCK`; field `epoch` in `daemon_cmd_t`; limits `SYNC_EPOCH_MIN` (2025-01-01) and `SYNC_EPOCH_MAX` (2099-12-31).
- `main/cmdq.h`, `main/cmdq.c`: the command is validated (range) at submit; applied it sets a one-shot request (`cmdq_take_sync`); `cmdq_fail_tag` lets the daemon mark a command DROPPED when the clock could not be set. Does not touch the state file. Two requests in one tick: the last wins.
- `main/hal_glue.h`, `main/hal_glue.c`: new `glue_sync_clock()` = HAL `clock_set_system()` + HAL `rtc_write()` when an RTC is configured (`clock.i2c_dev`), then `clock_update`. **In `--sim` the host clock is never touched** (returns 1). Test hook `glue_test_set_clock_setter()` (only with `GLUE_TEST_HOOKS`).
- `main/daemon.c`: `do_sync_clock()` called from the tick. Events: `CLOCK_SYNC` (old time, new time, change), `CLOCK_SYNC_SIM`, `CLOCK_SYNC_FAIL`.
- `http/main/http_server.c`: `sync_clock` is no longer 501. `value` = epoch seconds (integer, number or text), range 2025..2099, else 400 `invalid_command`. Message of a dropped command made generic (it also covers "engine could not do it").
- `main/tests/test_main.c`: new `t_sync_clock` (19 checks) -> main loop 232.
- `http/tests/test_http.sh`: 501 list no longer has `sync_clock`; 13 new checks -> HTTP 210.
- `http/API.md`, `README_START_HERE.md`, `FIX_PROGRESS.md`, this file.

## Rules / decisions (owner: confirm or change)
1. **Any authenticated source may set the clock** (cloud, HMI, ETH). The contract does not say who. Say if only local sources should be allowed.
2. **No limit on the size of the jump** (only 2025..2099). A cloud token holder can move the time by years. A step limit (for example 24 h when `clock_ok` is true) would block the main use: a board that booted with a stale time and no RTC.
3. **What a time jump changes:** flock age / light program by day, manual-override expiry (uses UTC), log timestamps. **What it does not change:** alarm delays, power / feed / restart timers (monotonic clock). Sensor-fault, ATS and feed logic is therefore not disturbed.
4. **A failed set (not root, no permission) or sim = command reported `rejected`** on `GET /api/command/<id>` plus an event. It is not a 5xx at submit time because the set runs in the next tick.
5. The RTC is written with the HAL rule (`rtc_is_ist` false = RTC holds UTC). If the RTC write fails but the system time was set: event `CLOCK_SYNC` with the reason, command stays `applied`.
6. Status keys `clock{synced,source,offset_s}` of contract D are NOT added here (step 5g-5).

## Tests (all run)
core 92, HAL 11, modules 40, storage 44, main loop **232**, HTTP **210**, `--sim --selftest` PASS, `-Wall -Wextra -Werror` clean, main loop under ASan+UBSan 232/232.
Break tests, both caught: (1) failed set not marked dropped -> `sync E` fails; (2) range check removed -> 3 `sync C` checks fail. Code restored byte for byte.

Run: `cd code/3_DEVICE_board/daemon && make test-all`

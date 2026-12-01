# CHANGES in this zip (Fix 5g-4: gen_start, reset_power; gen_stop stays 501)

On top of Fix 5g-3. Paths under `code/3_DEVICE_board/daemon/`. `core/`, `storage/`, `hal/` were NOT changed. **`modules/power.c` and `power.h` WERE changed (3 lines + 1 field, listed below).**

## Edited
- `modules/power.h`: `power_in_t` got `manual_start` (operator test run).
- `modules/power.c`: 3 lines. In the `ATS_GRID` and `ATS_GRID_FAIL_DEBOUNCE` cases `want_start = in->manual_start;`. Nothing else: all state changes, the interlock and the break-before-make gap are untouched. Ignored in every other state (LOCKOUT / FAULT need `reset_cmd`).
- `modules/tests/test_power.c`: +3 scenarios (test run on grid; grid fails during a test run; manual_start ignored in LOCKOUT) -> power 17 scenarios. `modules/README.md`: one line.
- `main/daemon_api.h`: commands `CMD_GEN_START`, `CMD_POWER_RESET`. (No `CMD_GEN_STOP`.)
- `main/cmdq.h`, `main/cmdq.c`: one-shot ATS requests (`cmdq_take_power`); `gen_start` time = `duration_s`, 0 = 600 s, capped at the manual limit; touches no state file, no precedence rule (like the feed / alarm commands).
- `main/power_wire.h`, `main/power_wire.c`: `pw_request_start`, `pw_request_reset`, `pw_manual_left_s`. The test run runs on the monotonic clock, ends when its time is up **or as soon as the ATS leaves GRID / GRID_FAIL_DEBOUNCE**. The reset is a one-shot request passed to the module's own reset edge.
- `main/daemon.c`: requests applied after the boot sync and just before `pw_tick`; events `POWER_GEN_TEST`, `POWER_RESET_CMD`, `POWER_REQUEST_REFUSED`; a refused request marks the command DROPPED (`rejected` over HTTP); both commands refused at submit with 400 when the io map has no ATS channels; status `pw_gen_test_left_s`.
- `main/status.h`, `main/status.c`: `power.gen_test_left_s` (added at the END of the power block, earlier keys keep their order).
- `http/main/http_server.c`: `gen_start` and `reset_power` are no longer 501 (no `value` needed; `duration_s` for `gen_start`). `gen_stop` is still 501, message now says why.
- `main/tests/test_main.c`: new `t_power_cmd` (30 checks) -> main loop 291. `http/tests/test_http.sh`: the 501 loop is now `gen_stop` only; 17 new checks -> HTTP 243.
- `http/API.md`, `README_START_HERE.md`, `FIX_PROGRESS.md`, this file.

## Rules / decisions (owner: confirm or change)
1. **gen_start = generator TEST RUN, never a transfer.** Run request ON for N seconds while on grid, contactors untouched. A forced transfer from the website is NOT built (separate, deliberate step if wanted).
2. Default 600 s, maximum = manual limit (default 14400 s). Last request wins. Not saved over a reboot.
3. Real grid failure during a test: the ATS takes over normally, the test ends and does not come back later.
4. Refused (reported `rejected` with the reason, never kept waiting): ATS busy, LOCKOUT, FAULT (gen_start); nothing to reset (reset_power).
5. `gen_stop` stays 501: owner question 7 (does the board stop the engine, or has the generator its own AMF controller?) is unanswered. `gen_start` stops by itself.
6. Any authenticated source may call both. The "confirm in UI" of the contract is a website job.
7. After a FAULT reset the module runs its normal 120 s COOLDOWN with the run request ON (existing `power.c` rule, found by the tests, NOT changed): unloaded, EB closed, safe, but unasked. Say if you want it removed.

## Tests (all run)
core 92, HAL 11, modules **45** (alarms 12, power 17, feed 16), storage 44, main loop **291**, HTTP **243**, `--sim --selftest` PASS, `-Wall -Wextra -Werror` clean (modules also `-Wpedantic`), main loop under ASan+UBSan 291/291 no report.
Break tests, all caught: (1) test run not ended when the ATS leaves grid -> 2 `pwrcmd C` checks; (2) gen_start accepted in any state -> 3 checks; (3) reset never reaches the module -> 6 checks; (4) default duration 6 s -> `pwrcmd B` default; (5) module honours `manual_start` in LOCKOUT -> module scenario fails. Code restored byte for byte.

Run: `cd code/3_DEVICE_board/daemon && make test-all`

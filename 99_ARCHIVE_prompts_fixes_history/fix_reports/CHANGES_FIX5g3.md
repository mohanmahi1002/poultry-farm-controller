# CHANGES in this zip (Fix 5g-3: feed_start, feed_stop, reset_feed)

On top of Fix 5g-2. Paths under `code/3_DEVICE_board/daemon/`. `core/`, `storage/`, `hal/` were NOT changed. **`modules/feed.c` and `feed.h` WERE changed (small, listed below).**

## Edited
- `modules/feed.h`: feed_in_t got `start_req` and `hold`; new block bit `FEED_BLK_MANUAL`.
- `modules/feed.c`: 2 lines. (1) `hold` sets the block bit `FEED_BLK_MANUAL`; the existing emergency path then stops a running cycle at once (both motors OFF in the same tick) and nothing starts. (2) In IDLE `start_req` counts like "hopper LOW" for that tick: **every other condition is unchanged** (window, blocks, no pan full, min-off, starts per hour, overload).
- `modules/tests/test_feed.c`: +2 scenarios (`sc_manual`) -> feed 16 scenarios; `modules/README.md` one line.
- `main/daemon_api.h`: commands `CMD_FEED_START`, `CMD_FEED_STOP`, `CMD_FEED_RESET`.
- `main/cmdq.h`, `main/cmdq.c`: one-shot feed requests (`cmdq_take_feed`); `feed_stop` hold time = `duration_s` (0 = manual default, capped by `manual_max_s`, same rule as manual commands); a feed_stop in the same tick cancels an earlier feed_start. `touches_state()` now lists the 4 state commands explicitly (feed / alarm / clock commands have no precedence rule, as before).
- `main/feed_wire.h`, `main/feed_wire.c`: `fw_request_start/stop/reset`; the hold runs on the monotonic clock (a `sync_clock` jump does not change it); ONE start attempt per request, the result and the reason are reported (`start_result`, `start_why`); last stop reason `manual`; block name `manual`.
- `main/daemon.c`: applies the requests just before the feed tick; events `FEED_START_CMD`, `FEED_HOLD`, `FEED_START_REFUSED`, `FEED_STOP` (operator stop); a refused start marks the command DROPPED (shows `rejected` over HTTP); the 3 commands are refused at submit with 400 when the io map has no feed channels.
- `http/main/http_server.c`: the 3 commands are no longer 501 (no `value` needed; `duration_s` for `feed_stop`).
- `main/tests/test_main.c`: new `t_feed_cmd` (29 checks) -> main loop 261. `http/tests/test_http.sh`: 16 new checks -> HTTP 226.
- `http/API.md`, `README_START_HERE.md`, `FIX_PROGRESS.md`, this file.

## Rules / decisions (owner: confirm or change)
1. **feed_start never bypasses a safety block or gate** (generator / ATS restart, critical heat, sensor fault, overload, min-off 10 s, starts per hour, window). It is ONE attempt: if refused, it is dropped with a reason, never kept waiting (no surprise start later when the generator stops).
2. **feed_stop = hard stop + hold.** Both motors OFF in the next tick (M1 and M4 together, NOT the normal "M4 runs on 10 s" clean-out), then no automatic feeding for `duration_s`. Default and maximum come from the manual-command settings (`manual_default_expiry` / `manual_max_s`). The hold is not "forever". Say if you prefer the normal stop sequence (M1 first, M4 runs on).
3. `feed_start` ends a hold early (operator decision). `feed_stop` wins over `feed_start` in the same tick.
4. Any authenticated source may start / stop / reset (stopping must always be possible).
5. `reset_feed` only clears the feed ALARM. The feed sensor alarm clears by itself.
6. A start with a full hopper is refused ("hopper is full"); in ALARM: "reset_feed first".
7. The hold is not saved over a reboot (after a reboot automatic feeding is allowed again, still subject to the 10 s boot gate).

## Tests (all run)
core 92, HAL 11, modules **42** (alarms 12, power 14, feed 16), storage 44, main loop **261**, HTTP **226**, `--sim --selftest` PASS, `-Wall -Wextra -Werror` clean, main loop under ASan+UBSan 261/261.
Break tests, all caught: (1) hold ignored by the wire -> 8 `feedcmd` checks fail; (2) `start_req` bypasses the blocks in the module -> generator and overload module checks fail; (3) refused request left pending -> `feedcmd B` (delayed start) fails. Code restored byte for byte.

Run: `cd code/3_DEVICE_board/daemon && make test-all`

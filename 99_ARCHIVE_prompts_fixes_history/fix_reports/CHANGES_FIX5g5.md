# CHANGES in this zip (Fix 5g-5: per-alarm ack_alarm + contract-D state keys)

On top of Fix 5g-4. Paths under `code/3_DEVICE_board/daemon/`. `core/`, `storage/`, `hal/` were NOT changed. **`modules/alarms.h` and `alarms.c` WERE changed (1 field + 2 lines, listed below).**

## What now works
1. **`ack_alarm {value:"<id>"}` and `POST /api/ack {alarm:"<id>"}`** acknowledge ONE alarm. `<id>` is a name from the state's `alarms[]` list (`critical_heat sensor_lost fan_fail_suspect sump_low heater_hw_fault bad_settings gen_start_fail ats_fault grid_fail feed_fail feed_sensor`). `"all"` / no value still acks everything. Unknown id = 400 `invalid_command`. A known id that cannot be acked now (not active, or already acked) is accepted, then reported `rejected` (event `ALARM_ACK_REFUSED` with the reason). Never kept waiting.
2. **State keys of contract D** that were missing: `alarms[]{id,level,state,since,acked,text}`, `feed.next_ts`, `board{device_id,firmware,daemon,agent,uptime_s,free_mem_kb,boot_count}`, `clock{ok,synced,source,offset_s}`.

## Files edited
- `modules/alarms.h`, `modules/alarms.c`: `alarm_in_t.ack_mask` (bit per channel, per-tick). In step 1 of `alarms_tick`: `if (ack_edge || in->ack_mask)` and a `continue` for channels not asked for. Ack-all, mute, buzzer, relay logic untouched. `modules/tests/test_alarms.c`: +1 scenario (`ack_mask`) -> 13. `modules/README.md`: one section.
- `main/daemon_api.h`: `daemon_cmd_t.alarm_mask` (0 = all, else exactly one bit); `alarm_bit_from_name()`.
- `main/cmdq.h`, `main/cmdq.c`: `cmdq_ack_t` + `cmdq_take_ack_req()` (the ack-all flag and up to 16 single requests with their command tags); validation: a mask with 2 bits is `DAEMON_ERR_BADARG`. `cmdq_take_ack()` kept (ack-all only, no longer used by the daemon).
- `main/alarm_wire.h`, `main/alarm_wire.c`: `aw_tick(..., ack_mask)`.
- `main/daemon.c`: the tick checks every single-alarm request against the module state BEFORE the tick: only ACTIVE-unacked or returned is acked; otherwise event `ALARM_ACK_REFUSED` + `cmdq_fail_tag` (command shows `rejected`). `alarm_since[]` (set at each ALARM_ON). `fill_status` builds `alarms[]`, `clock`, `board`, `feed.next_ts`. `read_mem_avail_kb()` reads `/proc/meminfo` every 10 s.
- `main/status.h`, `main/status.c`: the list, texts, `alarm_bit_from_name()`, the new keys.
- `main/hal_glue.h`, `main/hal_glue.c`: optional config `board.device_id`, `board.firmware`; `glue_clock_info()` (RTC configured / readable / skew).
- `http/main/http_server.c`: `ack_alarm` value and `/api/ack` `alarm` accept an id.
- `http/deploy/daemon.json.template`: `board` block (`device_id`, `firmware`, empty).
- `main/tests/test_main.c`: new `t_alarm_ack` (31 checks) -> main loop 322; fixture hook `g_board_id`. `http/tests/test_http.sh`: the two old "single id -> 400" checks replaced, 17 new -> HTTP 258.
- `http/API.md`, `README_START_HERE.md`, `FIX_PROGRESS.md`, this file.

## BREAKING change (read this)
The state key **`alarms` is now the contract-D list**. Before it was the object `{active[],unacked[],mask}`. That object is now **`alarm_summary`** (same content). I found no reader of the old object outside the daemon's own tests (website, agent, HMI, LAN use other shapes). If you have something of your own that reads `alarms.active`, change it to `alarm_summary.active`.

## Decisions I took (owner: confirm or change)
1. **`alarms[]` lists what the alarm MODULE has active** (or returned and waiting), not the raw core flags. An alarm still inside its delay (feed_sensor, 10 s) is not listed yet. `state` is `active` or `returned`; `since` = epoch of the last ALARM_ON (after a reboot a standing alarm gets a new `since`: the alarm state is not saved).
2. **A single-alarm ack of something not acknowledgeable is refused**, not silently "applied". Ack-all with nothing to ack stays applied (as before).
3. **`clock.synced` = `clock.ok`.** `source` = `rtc` / `system` / `unsynced`. The daemon knows no NTP, so `source` can never say `ntp`. `offset_s` = system minus RTC, `null` without RTC.
4. **`board.device_id` and `board.firmware` are config values** (`daemon.json` `board.*`), `null` when not set. I did not invent an id. `board.agent` is always `null` (the cloud agent has to add its own version).
5. **`feed.next_ts` is only set during the retry pause.** There is no feed schedule (owner question 10), so otherwise it is `null`.
6. Alarm texts are English one-liners in `status.c` (`alarm_texts[]`); change them there.

## Tests (all run)
core 92, HAL 11, modules **46** (alarms 13, power 17, feed 16), storage 44, main loop **322** (291 + 31), HTTP **258** (243 - 2 + 17), `--sim --selftest` PASS, `-Wall -Wextra -Werror` clean (modules also `-Wpedantic`), main loop under ASan+UBSan 322/322 no report.
Break tests, all caught, code restored: (1) module ignores `ack_mask` -> 7 checks; (2) engine never refuses a single ack -> 2; (3) single ack acts as ack-all -> 7; (4) `since` = now -> 1; (5) `next_ts` never set -> 1.

Run: `cd code/3_DEVICE_board/daemon && make test-all`

# poultryd HTTP API (Fix 4: runs on the REAL engine)

Plain HTTP/1.1, JSON only, `Connection: close`. No TLS, no keep-alive, no chunked bodies. Bind `127.0.0.1`; the cloud agent,
the HMI bridge and the LAN controller (`eth_ctrl`) are the only callers. Engine interface: `daemon/main/daemon_api.h` only.

Base URL `http://127.0.0.1:8080`. In the examples: `T` = cloud token, `TE` = ethernet token, `TH` = HMI token.
Every `curl` below was run against `poultryd --sim`. The HTTP regression suite reached **269 checks** in the previous complete fixed-port run. In the Fix 9 session, the dynamic-port suite was rerun and progressed through auth, state, command precedence and early acknowledgement cases, but exceeded the execution limit before completion. The earlier 269/269 count is historical evidence, not a fresh Fix 9 pass. See `AUDIT_FIX9.md`.

## Authentication and source

Config (`daemon.json`, block `http`): `bind`, `port`, `token_cloud`, `token_hmi`, `token_eth`, `trust_loopback`.
(`http.token` still works as an alias of `token_cloud`.) `""` or `"TODO_USER"` = token not used. All tokens in use must differ,
otherwise the HTTP server refuses to start (event `HTTP_AUTH_FAIL`); the control loop keeps running.

| Request | Result | Source name | Engine rank |
|---|---|---|---|
| `X-Auth-Token` = `token_cloud` | allowed | `ONLINE_WEB` | CLOUD |
| `X-Auth-Token` = `token_hmi` | allowed | `UART_HMI` | LOCAL |
| `X-Auth-Token` = `token_eth` | allowed | `ETH_CTRL` | LOCAL |
| token sent but not equal to any token | **401** (always, even from loopback) | - | - |
| no token, loopback peer, `trust_loopback: true` | allowed | `LOCAL_AUTO` | LOCAL |
| no token otherwise | **401** | - | - |

* A `source` in a body is ignored. The source comes only from authentication.
* Token comparison is constant time over all configured tokens.
* `GET /api/health` needs no token (init script and `update.sh` use it). It holds nothing sensitive.
* Precedence (engine): LOCAL beats CLOUD. HMI and ETH have the same rank (either may replace the other).

## Errors (shared contract A)

`{"ok":false,"error":"<snake_case_code>","msg":"<text>"}` plus extra members where noted.

| HTTP | `error` | Meaning |
|---|---|---|
| 400 | `bad_request` `invalid_json` `missing_field` `bad_field` `bad_query` `bad_id` `invalid_command` `unknown_command` `unsupported_value` `hold_not_supported` | bad request content |
| 401 | `unauthorized` | see table above |
| 404 | `not_found` `unknown_id` | unknown path / unknown command id |
| 405 | `method_not_allowed` | `Allow` header says which |
| 409 | `rejected_precedence` `stale_version` | higher source holds the output / settings base is old |
| 413 | `body_too_large` | body > 16 KB |
| 422 | `invalid_settings` `base_version_required` | settings refused |
| 431 | `header_too_large` | header > 4 KB |
| 500 | `engine_error` | |
| 501 | `not_implemented` | canonical command whose engine part is not wired yet (Fix 5) |
| 409 | `not_applicable_amf` | generator engine stop is owned by its AMF in the default mode |
| 503 | `queue_full` `busy` `too_many_clients` | `Retry-After: 1` |

Limits: header 4 KB, body 16 KB, 8 connections, 5 s per connection (stalled clients are dropped, the control loop is never blocked).

## GET /api/health
```
curl -s http://127.0.0.1:8080/api/health
{"version":"0.1.0","ok":true,"uptime_s":2,"tick_age_ms":504,"boot_count":1,"clock_ok":true,"settings_version":0,"loop_lag_ms":1,"loop_lag_max_ms":1,"late_ticks":0,"ticks":3,"unhealthy_ticks":0,"watchdog_kicks":2,"pl_heartbeat":true,"pl_heartbeat_toggles":2,"pl_heartbeat_errors":0,"log_write_errors":0}
```
`ok` is the engine's own health of its last tick (false before the first tick).

## GET /api/state  (alias GET /api/status)
```
curl -s -H "X-Auth-Token: $T" http://127.0.0.1:8080/api/state
{"mode":"auto","mode_source":"auto","mode_expires_utc":0,"overrides":0,"ts":1795268682,"settings_version":0,"target_c":25.0,"outputs":{"fans":[false,false,false,false],"pad":false,"heater":false,"light":false},"phase":"NORMAL", ...}
```
**Since Fix 5g-6 this is the full contract D shape** (the older keys `outputs`, `sensors`, `control`, `masks`, `alarm_summary`, `eff_target_dC` stay). Before that it was only the engine status plus the contract-D keys the engine already has (`ts`,
`settings_version`, `target_c`, and since Fix 5b `buzzer{on,muted}`, `alarm_relay`). Since Fix 5c also `power{enabled,source,state,fault,grid_ok,gen_ok,eb_closed,gen_closed,gen_start,load_mask,restart_gate,last_transfer_ts,gen_test_left_s}` (`gen_test_left_s` since Fix 5g-4: seconds left of an operator test run, 0 = none) (`{"enabled":false}` when the io map has no ATS channels) and 3 alarm names (`gen_start_fail`, `ats_fault`, `grid_fail`). Since Fix 5d also `feed{enabled,state(IDLE|START_M4|RUN|RUNON|RETRY_WAIT|ALARM),last_start_ts,last_stop_reason(none|hopper_high|pan_full|window_closed|blocked|manual),m1,m4,hopper_high,hopper_low,pan_full,overload,blocked_by,sensor_fault,in_window,starts_last_hour,failed_cycles}` (`{"enabled":false}` when the io map has no feed channels) and 2 alarm names (`feed_fail`, `feed_sensor`). `feed.next_ts` (since Fix 5g-5) is the epoch at which the retry pause ends while `state` is `RETRY_WAIT`, else `null` (feeding follows the hopper sensor; there is no schedule).

**Since Fix 5g-5 (contract D keys):**
- `alarms` is now the contract-D **list** `[{id,level,state,since,acked,text}]`: one entry per alarm the alarm module has ACTIVE (`state` `active`) or returned and still waiting for an ack (`returned`). `id` is the alarm name (`critical_heat sensor_lost fan_fail_suspect sump_low heater_hw_fault bad_settings gen_start_fail ats_fault grid_fail feed_fail feed_sensor`), `level` `CRITICAL|WARNING`, `since` = epoch of the last ALARM_ON, `acked` = acknowledged by an operator, `text` = plain-language description. An alarm that is still delaying (feed_sensor needs 10 s) is not listed yet. **BREAKING for readers of the old key:** `alarms` used to be the object `{active[],unacked[],mask}`; that object is now `alarm_summary` (same content, raw flags).
- `clock{ok,synced,source,offset_s}`: `ok` = `synced` = the HAL trusts the clock; `source` = `rtc` (an RTC is configured and agrees), `system` (no RTC configured) or `unsynced`; `offset_s` = system time minus RTC time, `null` without a readable RTC. The daemon has no NTP knowledge.
- `board{device_id,firmware,daemon,agent,uptime_s,free_mem_kb,boot_count}`: `device_id` and `firmware` come from the optional `daemon.json` keys `board.device_id` / `board.firmware` (`null` if not set, nothing is invented); `daemon` = the daemon version; `agent` is always `null` here (the cloud agent fills in its own version); `free_mem_kb` = `MemAvailable` of `/proc/meminfo` (`null` if unreadable; refreshed every 10 s).

**Since Fix 5g-6 (rest of contract D):**
- `phase` is `NORMAL|CRITICAL|FALLBACK` (upper case; the core's "sensor lost" phase is `FALLBACK`). **BREAKING:** it used to be `normal|critical|sensor_lost`. Nothing outside the daemon's tests read it.
- `fans[16]{id,installed,role,mode,desired,commanded,next_change_s,manual_until}`: always 16 entries, `id` 1..16. `role` `CYCLE|TEMP`; `mode` `AUTO|MANUAL_ON|MANUAL_OFF` (from the settings, or from an operator hold with an expiry). `desired` = what the controller wanted, `commanded` = what was written after operator holds and safety masks. `next_change_s` = seconds until the fan changes state **only for an installed CYCLE fan in AUTO, phase NORMAL, no hot override**, otherwise `null` (a TEMP fan follows the temperature, a held fan has no timer, FALLBACK/CRITICAL have no cycle). `manual_until` = epoch when an operator hold ends, else `null` (a `MANUAL_*` set in the settings has no expiry: `null`). The existing `outputs.fans` bool list stays.
- `pad{on,reason}`: `reason` is one of `manual_on manual_off disabled hot dry pulse_on pulse_off waiting_for_airflow sump_low sensor_lost no_demand on` (a safety mask shows its own reason, e.g. `sump_low`). `heater{on}`. `lights{on,mode}` with `mode` `AUTO|MANUAL` (MANUAL = an operator hold). `stage` = the TEMP stage the controller is at.
- `sensor{temp,rh,valid,age_s,sensors[{name,temp,rh,valid}]}`: degrees C and % with 1 decimal, `null` when not valid. `age_s` = age of the control sensor reading (`null` if the control sensor is not valid). The older `sensors[]` (tenths, `age_s` per sensor) and `control{}` stay.
- `ts_ist` = `"YYYY-MM-DD HH:MM:SS"` in IST (UTC+5:30, no DST), `null` while the clock is not trusted.
- `cmd_source` = who gave the last applied command: `cloud` or `local` (`auto` = none since boot; not saved over a reboot).
- `buzzer.muted_until` = epoch when the mute ends, `null` if not muted or muted until the next new alarm.
- `net{eth0,ip,gw,dhcp,internet,cloud_ok}`: the keys exist, every value is `null`: the daemon has no network layer, the cloud agent fills them in.

## GET /api/settings, PUT /api/settings
```
curl -s -H "X-Auth-Token: $T" http://127.0.0.1:8080/api/settings
```
PUT is a **merge** into the current settings and needs `base_version` (alias `version`) = the version you read:
```
curl -s -X PUT -H "X-Auth-Token: $T" -d '{"base_version":0,"target_c":26.5,"manual_max_s":99999999}' http://127.0.0.1:8080/api/settings
{"ok":true,"version":1,"applied_at":1795268684,"clamped":["manual_max_s"],"unknown":[]}

curl -s -X PUT -H "X-Auth-Token: $T" -d '{"target_c":26.5}' http://127.0.0.1:8080/api/settings
HTTP 422 {"ok":false,"error":"base_version_required","msg":"rejected: base_version: missing: send the version these settings are based on","version":1}

curl -s -X PUT -H "X-Auth-Token: $T" -d '{"base_version":0,"target_c":26.0}' http://127.0.0.1:8080/api/settings
HTTP 409 {"ok":false,"error":"stale_version","msg":"stale: base_version: stale (sent 0, current 1), read the settings again","version":1}
```
Out-of-range values are clamped and listed in `clamped`; invalid combinations give 422 `invalid_settings`; nothing is applied then.
Settings schema: `storage/settings_schema.md`.

## POST /api/command  -> 202
Flat body: `{"id":"C12","cmd":"<name>","channel":"<opt>","value":<opt>,"duration_s":<opt>}`.
`id` optional (1..23 chars `A-Z a-z 0-9 _ - .`); the daemon makes `H<n>` if absent. `reason` is accepted and ignored for now.

| `cmd` | fields | engine action |
|---|---|---|
| `set_fan_mode` | `channel` `fan1`..`fan16`, `value` `AUTO` / `MANUAL_ON` / `MANUAL_OFF`, `duration_s` optional | MANUAL_*: hold that fan (expires: `duration_s` or the default, capped by `manual_max_s`). AUTO: release that one fan |
| `set_light_mode` | `value` `AUTO` / `ON` / `OFF`, `duration_s` | same, for the lights |
| `ack_alarm` | `value` = `"all"` (or absent) or ONE alarm id from the state's `alarms[]` list (e.g. `"sensor_lost"`) | acknowledge all active alarms, or just that one (the others stay unacked and the buzzer keeps sounding for them). An unknown id gives 400 `invalid_command`. A known id that cannot be acknowledged right now (not active, or already acknowledged) is accepted, then reported `rejected` (poll `GET /api/command/<id>`; event `ALARM_ACK_REFUSED` says why). Ack never changes the alarm relay. Single-alarm ack since Fix 5g-5. |
| `mute_alarm` | `value` = minutes (integer 0..1440, number or text), optional | silence the buzzer. 0 or no value = until the next NEW alarm; N = also re-sounds after N minutes if a CRITICAL is still unacked. The alarm relay is never changed. Since Fix 5g-1. |
| `sync_clock` | `value` = UTC time in epoch seconds (integer, number or text, 1735689600..4102444799 = 2025..2099) | sets the system time (and the RTC when one is configured). Needs root on the board. In `--sim` the host clock is never changed: the command is accepted, then reported as `rejected` with a message (poll `GET /api/command/<id>`). If the board cannot set the time the same happens and `CLOCK_SYNC_FAIL` is logged. Success is logged as `CLOCK_SYNC`. Since Fix 5g-2. |
| `set_feeder` | `channel` = `main_feeder`, `feed_line1`, `feed_line2`, `feed_line3`, or `feed_line4`; `value` = `ON` / `OFF` | independently latches the selected manual feeder motor ON or OFF. No schedule, cycle timer, sensor sequence, or automatic restart is used. All five outputs are OFF at daemon startup and are forced OFF on shutdown/failsafe/output-write failure. |
| `gen_start` | `duration_s` (optional) | **generator TEST RUN**: the run request (`gen_start` output) goes ON for `duration_s` seconds (0 / absent = 600 s, capped at the manual limit `manual_max_s`, default 14400), then drops by itself. The ATS must be in `GRID` or `GRID_FAIL_DEBOUNCE`; **no contactor moves, no transfer**. A second `gen_start` replaces the first (last wins). Refused (command shows `rejected` + reason, event `POWER_REQUEST_REFUSED`) when the ATS is busy (any other state), in `GEN_LOCKOUT` or `FAULT` (`reset_power` first). If the grid really fails during the test, the ATS takes over the normal way and the test ends. `hold:true` is 400. 400 `invalid_command` when the io map has no ATS channels. Since Fix 5g-4. |
| `reset_power` | | clears the ATS `FAULT` or `GEN_LOCKOUT` (the module goes through BREAK with both contactors open, or starts a new generator attempt). Refused (`rejected`, reason `nothing to reset`) in any other state. Does NOT prove a stuck contactor is free: there is no aux feedback, check it physically. Since Fix 5g-4. |
| `gen_stop` | | **409 `not_applicable_amf`** in the default `amf` mode: engine stop is owned by the generator AMF; `gen_start` test runs stop automatically. Board-driven engine stop mode is blocked until the owner supplies the verified GEN_STOP interface and safe stop sequence. |
| `set_feeder` | | 400 `invalid_command` for an unknown channel or value; the channel must be one of the five named manual feeder outputs |

`hold:true` is refused (400 `hold_not_supported`): a manual command never lasts forever. Unknown `cmd` is 400 `unknown_command`
(the old 6.2 names `set_output`, `arm` are gone).
```
curl -s -X POST -H "X-Auth-Token: $T" -d '{"id":"C1","cmd":"set_fan_mode","channel":"fan2","value":"MANUAL_OFF","duration_s":300}' http://127.0.0.1:8080/api/command
{"ok":true,"id":"C1","state":"queued","source":"ONLINE_WEB"}

# same id again: never executed twice (state = whatever it is now)
{"ok":true,"id":"C1","state":"applied","source":"ONLINE_WEB","duplicate":true,"msg":""}

# a local source (ETH / HMI) holds the output
curl -s -X POST -H "X-Auth-Token: $T" -d '{"id":"C9","cmd":"set_fan_mode","channel":"fan2","value":"MANUAL_ON"}' http://127.0.0.1:8080/api/command
HTTP 409 {"ok":false,"error":"rejected_precedence","msg":"rejected: active command from a higher source","id":"C9","state":"rejected"}
```
`202` = accepted into the queue. The engine runs it on its next tick (<= 1 s). Commands refused at once (400/409) are remembered
too, so polling their id works. A 503 (queue full) is **not** remembered: retry with the same id.

## GET /api/command/\<id\>
```
curl -s -H "X-Auth-Token: $T" http://127.0.0.1:8080/api/command/C1
{"ok":true,"id":"C1","state":"applied","applied_at":1795268683,"msg":"","source":"ONLINE_WEB"}
```
`state`: `queued` | `applied` | `rejected` | `expired`. `applied_at` is the engine's epoch seconds when applied, else `null`.
`expired` = no engine result within 30 s (tick stalled) or the engine forgot it. The daemon remembers the last 64 ids **in memory**
(lost on restart). Unknown id: 404 `unknown_id`.

## POST /api/ack
```
curl -s -X POST -H "X-Auth-Token: $T" -d '{"alarm":"all"}' http://127.0.0.1:8080/api/ack
{"ok":true,"id":"H3","state":"queued","source":"ONLINE_WEB"}
```
`alarm` is `"all"` (default) or one alarm id (Fix 5g-5, same rules as `ack_alarm` above; unknown id = 400 `invalid_command`). `mute_min` (integer 0..1440) = acknowledge and mute in one request (same rules as `mute_alarm`); the answer carries `"mute":"requested"`. Anything else gives 400 `bad_field`. (Since Fix 5g-1; before it was `not_implemented`.)

## GET /api/events?since=\<seq\>&max=\<n\>
`since` default 0, `max` default 100, capped at 200, must be >= 1.
```
curl -s -H "X-Auth-Token: $T" "http://127.0.0.1:8080/api/events?since=0&max=2"
{"ok":true,"epoch":1,"oldest_seq":1,"last_seq":4,"events":[{"seq":1,"ts":1795268680,"kind":"config","utc":1795268680,"level":1,"code":"SETTINGS_FALLBACK","text":"settings loaded from defaults"},{"seq":2,"ts":1795268680,"kind":"health","utc":1795268680,"level":1,"code":"STATE_FALLBACK","text":"state loaded from defaults"}],"next_seq":2,"more":true}
```
`kind` is one of `telemetry alarm power feed config command boot health` (derived from `code`; samples are not events, so
`telemetry` never appears here; `power` (Fix 5c) and `feed` (Fix 5d: `FEED_START FEED_STOP FEED_END FEED_RETRY FEED_ALARM FEED_RESET FEED_BLOCKED FEED_SENSOR`) are logged). `epoch` changes only when the log is wiped
(the engine keeps `<data_dir>/log_epoch`). `utc`, `level`, `code`, `text`, `next_seq`, `more` are older members, kept.


## Manual feeder outputs (revised)

The live daemon supports exactly five independent feeder outputs: `main_feeder`, `feed_line1`, `feed_line2`, `feed_line3`, and `feed_line4`. They are operator-controlled only; there are no feeder sensor inputs, automatic sequences, schedules, cycle timers, or automatic start/stop behavior.

Example: `POST /api/command` with `{"cmd":"set_feeder","channel":"main_feeder","value":"ON"}`. Use `value` exactly `ON` or `OFF`. The state is latched in daemon RAM until the next manual command; it returns OFF at daemon startup/restart and is forced OFF by failsafe or output-write failure.

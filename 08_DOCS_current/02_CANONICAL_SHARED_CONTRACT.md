# 02. CANONICAL SHARED CONTRACT (proposal that removes every mismatch found)

**Status: UPDATED FOR THE FIVE-MOTOR MANUAL FEEDER CHANGE. This document reflects the revised project behavior; verify physical mappings against the actual board before programming.**
It is built on what was already tested (Task 6.2 HTTP API, Task 6.1.1 storage, Task 8 cloud sync) so that the least code has to change.
Where the current code differs, the file `review/14_CONNECTIONS_MATRIX.md` lists the exact change.

## A. Naming and units
- Fans `F01`..`F16` (index 0..15 in arrays, ids 1..16 in JSON `id`). Channels in daemon: `fan1`..`fan16`, `pad`, `heater`, `light`, `buzzer`, `alarm_relay`, `main_feeder`, `feed_line1`, `gen_start`, `gen_stop`, `eb_contactor`, `gen_contactor`, `feed_line2`, `feed_line3`, `feed_line4`.
- JSON units: temperature degC (float), RH %, time epoch **seconds** UTC (`ts`), durations seconds unless the key says `_min`. Core internals may use 0.1 degC / ms; conversion only in the storage layer.
- Display time: `DD-MM-YYYY HH:MM:SS IST` and ISO-8601 `+05:30`. Store UTC internally.
- Errors from any HTTP/JSON service: `{"ok":false,"error":"<snake_case_code>","msg":"<short text>"}` (the key is **`error`** everywhere; `code.gs` must change from `err`).

## B. I/O signal map (PL AXI GPIO). **The revised relay bus uses 30 logical output bits (0–29).**

Outputs (AXI GPIO out, widen to 32 bits, bit n of `relay_in`/`relay_out`):

| bit | signal | failsafe state (owner must confirm) |
|---|---|---|
| 0-15 | F01..F16 | pattern (default F01..F08 ON) |
| 16 | ALARM_RELAY | ON |
| 17 | BUZZER | ON |
| 18 | PAD | OFF |
| 19 | HEATER | OFF |
| 20 | LIGHTS | hold / OFF |
| 21 | MAIN_FEEDER | OFF |
| 22 | FEED_LINE1 | OFF |
| 23 | GEN_START | hold last / OFF |
| 24 | GEN_STOP | OFF |
| 25 | EB_CONTACTOR | **HOLD last value, never force OFF** (forcing it OFF cuts grid power to all fans) |
| 26 | GEN_CONTACTOR | **HOLD last value, never force ON** |
| 27 | FEED_LINE2 | OFF |
| 28 | FEED_LINE3 | OFF |
| 29 | FEED_LINE4 | OFF |
| 30-31 | spare | OFF |

Inputs (AXI GPIO in, 16 bits, 8 used): 0 `EB_SENSE`, 1 `GEN_SENSE`, 2 `SUMP_FLOAT`, 3 `ESTOP_OK`, 4 `HEATER_HW_OK`, 5-15 spare. No feeder-related sensor inputs are required or consumed.
Heartbeat: separate AXI GPIO; Linux toggles bit0 at least every 2 s; PL failsafe timeout 10 s.
`io_map.json` (daemon) maps each logical name to `{backend: sysfs_gpio|axi_gpio|sim, index|address+bit, active_low}`. Pins/addresses are `TODO_USER` / `TODO_FROM_XSA` until supplied.

## C. Daemon HTTP API (poultryd, loopback `127.0.0.1:8080`; LAN listener is a separate port with its own key)

Authentication and source: header `X-Auth-Token`. Each token is bound to a source in `/etc/poultryd/daemon.json`:
`token_cloud -> ONLINE_WEB`, `token_hmi -> UART_HMI`, `token_eth -> ETH_CTRL`. Loopback request with **no** token is read-only, or `LOCAL_AUTO` for internal use. A wrong token is always 401. The body can never choose its own source.

| Method + path | Purpose | Success body |
|---|---|---|
| `GET /api/health` | liveness for the updater/agent | `{ok,version,uptime_s,tick_age_ms,boot_count,clock_ok,settings_version}` |
| `GET /api/state` (alias `/api/status`) | full live state (keys in section D) | state JSON |
| `GET /api/settings` | current settings document | settings JSON incl. `version` |
| `PUT /api/settings` | replace/merge settings; body must carry `version` it was based on | `{ok,version,applied_at,clamped:[...]}`; 409 if `version` stale; 422 if invalid |
| `POST /api/command` | queue a command | **202** `{ok,id,state:"queued"}` |
| `GET /api/command/<id>` | poll a command | `{ok,id,state:"queued|applied|rejected|expired",applied_at,msg}` |
| `POST /api/ack` | acknowledge/mute alarms | `{ok}` body `{alarm:"<id>|all", mute_min?}` |
| `GET /api/events?since=<seq>&max=<n>` | store-and-forward feed | `{ok,epoch,oldest_seq,last_seq,events:[{seq,ts,kind,...}]}` (`max` default 100, cap 200) |

Event `kind`: `telemetry | alarm | power | feeder_manual | config | command | boot | health`. `seq` is monotonic and survives reboot; `epoch` changes only if the log is wiped.
Command body (flat, no nesting): `{"id":"C12","cmd":"<name>","channel":"<opt>","value":<opt number|bool|string>,"duration_s":<opt>,"reason":"<opt>"}`.

**Canonical command names** (cloud `COMMANDS` table, web buttons, HMI and LAN all use these):
`set_fan_mode {channel:"fanN", value:"AUTO|MANUAL_ON|MANUAL_OFF", duration_s|hold}`, `set_light_mode {value:"AUTO|ON|OFF"}`,
`set_feeder {channel:"main_feeder|feed_line1|feed_line2|feed_line3|feed_line4", value:"ON|OFF"}`, `gen_start`, `gen_stop` (both need confirm in UI), `reset_power`, `ack_alarm {value:"<id>|all"}`, `mute_alarm {value:<minutes>}`, `sync_clock {value:<epoch_s>}`.
Each returns an `applied`/`rejected` result with `applied_at` (board epoch) and a reason (precedence, clamp, interlock).

## D. `state` JSON (what `/api/state` returns and what the dashboard shows)
`ts, ts_ist, clock{ok,synced,source,offset_s}, sensor{temp,rh,valid,age_s,sensors:[{name,temp,rh,valid}]}, target_c, stage, phase(NORMAL|CRITICAL|FALLBACK),
fans[16]{id,installed,role,mode,desired,commanded,next_change_s,manual_until}, pad{on,reason}, heater{on}, lights{on,mode}, buzzer{on,muted_until}, alarm_relay,
power{source(EB|GEN),state,last_transfer_ts}, feeders{enabled,items:[{id,name,on} x 5]}, alarms[]{id,level,state,since,acked,text},
net{eth0,ip,gw,dhcp,internet,cloud_ok}, cmd_source, settings_version, board{device_id,firmware,daemon,agent,uptime_s,free_mem_kb,boot_count}`.

## E. `settings` JSON (versioned; owner edits through website)
`version` (int, +1 on every accepted change), `updated_at`, `updated_by`(source), `flock_start_date`, `clock_policy`,
`cycle{x_on_min,y_off_min,stagger_s,hot_override_above_c}`,
`temp{target_c|age_curve[{day,target_c}],start_offset_c,step_c,hysteresis_c,min_on_s,min_off_s,start_delay_s,rotate,stage_groups[],rh_influence{on,above_pct,shift_c}}`,
`humidity{rh_low_limit,pad_rh_block}`, `pad{temp_limit_c,delay_min,min_temp_c,pulse_on_min,pulse_off_min,min_on_s,min_off_s,sump_float_enabled}`,
`heater{on_offset_c,off_offset_c,max_fans_on}`, `lights{program[{from_day,on_h,off_h}],manual_expiry_min}`,
`feed` (legacy settings may be retained for round-trip compatibility but are ignored; no feeder schedule or automation runs), `power{...}`, `limits{critical_temp_c,safe_min_c,safe_max_c,sensor_lost_s}`, `manual{default_expiry_min,hold_allowed}`,
**`fans[16]{id,installed,role:"CYCLE|TEMP",mode:"AUTO|MANUAL_ON|MANUAL_OFF",offset_c}`** (this per-fan block is mandatory; the core must support it).
Founding rule: the daemon clamps every value to hard safe limits and answers which fields were clamped.

## F. Cloud (Apps Script) JSON API. One endpoint, `POST` body `text/plain`: `{key, action, ...}` -> `{ok, role, ...}`
Roles: `viewer, operator, admin` (people) and `device` (board). Keys are SHA-256 hashed in Script Properties.

| action | who | request | response |
|---|---|---|---|
| `status` | viewer+ | - | **full dashboard snapshot** = last `state` sent by the board + `online`, `last_report_ts`, `server_now`, `role` |
| `settings_get` | viewer+ | - | `{settings, version, applied_version, pending}` |
| `settings_put` | admin | `{settings, base_version}` | `{id, version, status:"queued"}`; becomes a request to the daemon |
| `command` | operator+ | `{cmd, args}` using canonical names | `{id,status:"queued"}` |
| `command_status` | viewer+ | `{id}` | `{state:"queued|delivered|applied|rejected|expired|failed", applied_at, result}` |
| `alarms` | viewer+ | `{n}` | rows from the alarms tab |
| `logs` | viewer+ | `{tab, n}` | `{header, rows}` for `telemetry, commands, alarms, power_events, feed_events, config_changes, board_health` |
| `board` | viewer+ | - | board details (clocks, memory, network, GPIO lines) |
| `sync` / `telemetry` / `events` / `pull` / `applied` | device | as in current `code.gs` | as in current `code.gs` |

## G. Rules every agent must keep
1. Fail-safe first; no invented pins, addresses or registers (`TODO_USER`).
2. No `"all OFF on restart"`: after reboot the daemon resumes AUTO from saved state.
3. Feeder ON/OFF requests are operator actions through the dashboard, cloud, or supported HMI/LAN API. They remain latched in daemon RAM until another manual command or shutdown/failsafe; do not treat them as a substitute for an electrical safety circuit.
4. Cloud/HMI/LAN values are requests; the daemon validates and clamps.
5. Secrets (keys, tokens) never in GitHub or in URLs. Long random keys, not `12345`.
6. Each deliverable ships with a README: install steps, assumptions, tested/not tested, and tests that print PASS/FAIL.
7. PuTTY instructions: one short command per line, no long heredocs. Reply in simple English.

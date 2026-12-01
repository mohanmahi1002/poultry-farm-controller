# 14. CONNECTIONS MATRIX: how each part talks to the next, and what is broken

Each row is one interface (one "wire" in the architecture diagram of `docs/01`). Status: **OK** works as written, **BROKEN** cannot work today, **UNVERIFIED** cannot be tested without hardware/tools.
"Change" says which side moves to the contract (`docs/02`). Evidence comes from reading both sides and from the failed integration attempts in `10_TEST_RESULTS.md` section B.

| # | From -> To | Status | What each side does today | Change needed (to match contract) |
|---|---|---|---|---|
| C-1 | **Website -> Apps Script** (action names) | BROKEN | Web calls `status, settings_get, command, command_status, alarms, logs`. Backend knows `status, recent, command, setting, sync, telemetry, events, pull, applied`. | Backend adds `settings_get, settings_put, command_status, alarms, logs, board`. Web uses `settings_put` instead of fake commands. |
| C-2 | Website <- Apps Script (error and role) | BROKEN | Backend `{ok:false, err:'x'}`, no `role`. Web reads `error` and `role`; with no `role` all controls stay locked. | Both use `error`; backend adds `role` on every OK response. |
| C-3 | Website -> Apps Script (command shape and names) | BROKEN | Web: `{type, params}` with `feed_now, generator, light, ack_alarms, sync_clock`. Backend: `{cmd, args}` with `ack_alarm, mute_alarm, feed_request, feed_stop, reset_feed, reset_power`. | Canonical names (contract C): `set_fan_mode, set_light_mode, feed_start, feed_stop, reset_feed, gen_start, gen_stop, reset_power, ack_alarm, mute_alarm, sync_clock`; request body `{cmd, args}`. |
| C-4 | Website <- Apps Script (status payload) | BROKEN | Web needs `temp, rh, target, stage, fans[16], pad, heater, light, alarms, network, clock, trend, power, command_source, board`. Backend returns `online`, `last_report_s_ago`, `last_sample`. | Backend stores the board's full `state` JSON and returns it (B-2). |
| C-5 | Website <-> Apps Script (time unit) | BROKEN | Web: epoch **ms**. Backend: epoch **s** (`Math.floor(ms/1000)`). | Contract: seconds. Web multiplies by 1000 for `Date`. |
| C-6 | Website -> settings (data model) | BROKEN | Web settings: `fans{list[{id,installed,role(TEMP/CYCLE/ALWAYS/OFF),mode(AUTO/ON/OFF),offset}],cycle,temp}` and `sp{mode,target_c,curve[{age,temp}],rh_min,rh_max,pad{on_above_c,...},heater{on_below_c,...},light{on,off},feed[{time,secs}]}`. Daemon storage: its own `settings_schema.md` (flat, 8 fans). | One schema, contract E. Both web and storage migrate to it. |
| C-7 | **Agent -> Apps Script** (`sync`) | OK (mock) | Agent posts `{key, action:'sync', epoch, events[], applied[], state?...}`, receives `commands[]`, `settings[]`, `acked_id`. Tested 29/29 against `code.gs`-compatible mock, and `code.gs` tested 65/65 on its own mock. **Never run together on real Google.** | Add `state` upload (D-D3). Run `agent_it.py` against `gas_harness`-backed Node server as a combined test. |
| C-8 | Agent <- Apps Script (commands/settings) | BROKEN (semantics) | Backend delivers `{id, cmd, args, by, ttl_s}` and settings as single `{id, name, value}`. | After B-5/B-4: settings delivered as `{id, version, settings{...}}`; commands as `{id, cmd, args}` with canonical names. |
| C-9 | **Agent -> Daemon** `GET /api/events` | BROKEN | Agent: `?since=<id>&limit=<n>`; expects `{epoch, oldest_id, last_id, events:[{id,ts,kind,...}]}`. Daemon (6.2 docs): `?since=<seq>&max=<n>`; items carry `seq`. | Contract C: `since,max`; `epoch, oldest_seq, last_seq, events[{seq,ts,kind}]`. Pick `seq` and change agent. |
| C-10 | Agent -> Daemon `POST /api/command` | BROKEN | Agent sends the whole cloud object `{id, cmd, args, by, ttl_s}` with `Authorization: Bearer <tok>`. Daemon needs flat `{cmd, channel?, value?, reason?}` and `X-Auth-Token`; replies `{"ok":true,"source":"cloud"}`. Agent waits for `applied_at`. | Contract C: flatten args; header `X-Auth-Token`; daemon returns 202 + `id`; agent polls `GET /api/command/<id>`. |
| C-11 | Agent -> Daemon settings | BROKEN | Agent `POST /api/settings`; daemon accepts `PUT` only (POST -> 405). Daemon treats a partial document as defaults for missing keys. | `PUT` with the full document + `base_version`; daemon answers `version`, `applied_at`, `clamped`. |
| C-12 | Agent -> Daemon `GET /api/state` | MISSING | Not used; daemon has `/api/status`. | Alias `/api/state`; agent uploads it each sync. |
| C-13 | **HMI bridge -> Daemon** | BROKEN | Bridge uses `/api/v1/...` and sends `"source"` in the body. | Contract C paths; source bound to `token_hmi` (`UART_HMI`), not chosen by the caller. |
| C-14 | **LAN controller -> Daemon** | MISSING | `ETH_CTRL` only documented (`docs/lan_api.md`) + mock. | Implement `eth_ctrl` service with `token_eth` (`ETH_CTRL`). |
| C-15 | **HTTP server (6.2) <-> Engine (6.1.2)** | BROKEN | Different `daemon_api.h` (6.2 assumed: `daemon_get_status_json(buf,n)`, `daemon_get_health_json`, `daemon_get_settings_json`, `daemon_get_events_json(since,max,...)`, `daemon_put_settings_json(json,...)`, `daemon_submit_cmd(cmd,...)`, `http_start(const http_cfg_t*)`, `http_service(void)`, `http_stop(void)`. 6.1.2 provides: `daemon_status_json(d,...)`, `daemon_settings_json(d,...)`, `daemon_events_json(d,since,max,...)`, `daemon_health_json(d,...)`, `daemon_put_settings(d,json,len,src,err,en)`, `daemon_submit_command(d,c,err,en)`, `http_start(d,bind,port,err,en)`, `http_service(h)`, `http_stop(h)`; command struct and error codes differ). | One header. Either edit 6.2's "ENGINE ADAPTER" block (its README says that is the only place to edit) or make 6.1.2 call 6.2's `http_*` API. Pass the daemon pointer through a small file-scope variable in the adapter. |
| C-16 | **Engine (6.1.2) <-> HAL (Task 5)** | BROKEN | `hal_glue.c` written for an *assumed* HAL (`hj_*`, `hal_sensor_t.temp_c`, `io_write/io_read`, `vsensor_open/poll`, `clock_open`). Real HAL has `io_set/io_get`, `vsensor_get`, `mb_poll(...,&hal_sensor_t{temp_dC,rh_dPct,...})`, `wd_open(w,path,timeout)`, `hal_clock.h`. Build fails. | Rewrite `hal_glue.c` against the real headers (D-C5.1). |
| C-17 | Engine <-> Storage (6.1.1) | OK (assembled) | Works when `core`, `hal`, `storage` are siblings (25/25). `main.mk` breaks when including `storage.mk` (lazy `MAIN_DIR`). | Fix `main.mk` (D-C5.2); single `daemon/` tree. |
| C-18 | Engine <-> Core (Task 4) | OK | `core_tick` used by 6.1.2 (64/64 with stubs for the HAL). Limits: 8 fans, one global fan mode. | Extend core (D-C1.1/2). |
| C-19 | Engine <-> Modules (Task 7) | MISSING | Not called anywhere. | Wire alarms/power/feed (D-C3.1). |
| C-20 | Engine -> PL heartbeat | MISSING | No heartbeat written. | D-C5.5. |
| C-21 | Engine -> Outputs via `io_map.json` | UNVERIFIED | HAL backends tested in sim and on temp dirs; not on real GPIO/AXI. 27 signals needed; Task 1/2 provide 24. | Contract B (32 bits); bench tests. |
| C-22 | Linux (dtsi) <-> PL (Vivado) addresses | UNVERIFIED | dtsi has `TODO_FROM_XSA`; `build.tcl` defines `0x4120_0000/0x4121_0000/0x4122_0000/0x43C0_0000`. | Generate dtsi from the new XSA; make `io_map.json` and dtsi use the same addresses. |
| C-23 | Vivado Task 1 <-> Task 2 | BROKEN | Placeholder failsafe with different ports/polarity (D-A1/A2). | Use Task 2 module, 32 bits. |
| C-24 | Vivado versions <-> PetaLinux versions | BROKEN | 2023.2 scripts, owner on 2024.1 (Vivado) / 2024.2 (PetaLinux). | Same version everywhere (D2). |
| C-25 | New system <-> old `gpio-agent` | UNSAFE | Old boot script resets all outputs OFF. | Disable at install (D-B6). |
| C-26 | Sensor (RS485) <-> HAL Modbus | UNVERIFIED | Registers/baud `TODO_USER`; HAL tested with a pty-simulated slave. | Owner supplies datasheet; bench test with USB-RS485. |

## Source tags across all parts
Required: `ONLINE_WEB, ETH_CTRL, UART_HMI, LOCAL_AUTO`. Today: Task 6.1.1 `AUTO/SCHEDULE/CLOUD/LOCAL`; Task 6.2 `cloud`/`local`/`sim`; Task 10 own names; Task 8 role names. **Fix:** define the enum once in the daemon header and in the contract; map tokens to sources in `daemon.json`.

## Time units across all parts
Core: ms monotonic; storage: 0.1 degC integers and seconds; JSON contract: degC float and epoch seconds; web today: epoch ms. Convert only at the storage/HTTP boundary and test round trips.

## Suggested integration test ladder (each rung must pass before the next)
1. `daemon` builds from one tree with real HAL + real storage + core + modules (sim backend). 2. `curl` the daemon API on the PC using the contract fixtures. 3. Agent against the real daemon in sim, with a Node/`gas_harness`-backed fake Apps Script. 4. Website (headless) against that fake Apps Script. 5. Same on the real board with outputs unloaded. 6. Real Google. 7. Lamps, then motors with HOA in a safe position.


---
## Fix 10 connection acceptance status (W8 vocabulary)

`OK` means a matching host/mock or daemon-simulator test passed in this session; it does not mean the physical target is certified. `UNVERIFIED` means implementation exists but an end-to-end/target check remains. `BLOCKED-OWNER` means the owner must supply hardware data.

| ID | Fix 10 status | Current evidence / blocker |
|---|---|---|
| C-1 | **OK** | Apps Script endpoint/action coverage: `gas_harness.js` 146/146. |
| C-2 | **OK** | Structured errors and role responses: `gas_harness.js` 146/146. |
| C-3 | **OK** | Canonical command actions and request validation: `gas_harness.js` 146/146; website static contract 12/12. |
| C-4 | **UNVERIFIED** | Status snapshot/read-back code is covered by the Apps Script harness; live Google Sheets deployment and real website-to-Google request were not tested. |
| C-5 | **OK** | Epoch-seconds/IST handling static contract check 12/12; browser rendering not tested. |
| C-6 | **PARTLY** | Supported contract-E mapping is exercised by real agent + real daemon simulation 57/57; unsupported fields remain explicitly rejected. Not all of section E is implemented. |
| C-7 | **UNVERIFIED** | Apps Script harness 146/146 and agent mock 123/123 pass separately; live Google deployment and combined real Google path not run. |
| C-8 | **PARTLY** | Versioned supported settings flow tested end-to-end through real agent and daemon sim; blocked contract-E fields still rejected. |
| C-9 | **OK** | Real agent/daemon sim 57/57 covers canonical event retrieval and state/event cursor behavior. |
| C-10 | **OK** | Real agent/daemon sim 57/57 covers authenticated command submission, polling, rejected results and kill/restart recovery. |
| C-11 | **PARTLY** | PUT/base_version, merge, 409, supported field conversion, clamped[] and reverse read-back tested; unsupported contract settings remain unimplemented. |
| C-12 | **OK** | Agent uploads current daemon state; agent real-sim suite 57/57 checks the state snapshot. |
| C-13 | **OK** | Current UART bridge against fixture 55/55 and real `poultryd --sim` 51/51; physical UART panel not tested. |
| C-14 | **OK** | ETH_CTRL authenticated loopback suite 9/9; target Ethernet PHY/link not tested. |
| C-15 | **OK** | Real HTTP API suite 273/273, including source binding, spoof resistance and oversized settings-document rejection. |
| C-16 | **OK** | Main daemon uses real HAL/storage; daemon fast suite includes main 357/357. |
| C-17 | **OK** | Single live daemon tree build and main test 357/357. |
| C-18 | **OK** | Core regression 92/92. |
| C-19 | **OK** | Alarm/power/feed modules 46/46. |
| C-20 | **UNVERIFIED** | Daemon healthy-tick heartbeat simulation passes; no PL hardware heartbeat/failsafe timing test. |
| C-21 | **UNVERIFIED** | 32-bit 27-channel simulation map and output port exist; no physical output read-back/relay bench test. |
| C-22 | **BLOCKED-OWNER** | Actual XSA and verified MYIR board/preset/AXI addresses are required; no addresses were invented. |
| C-23 | **UNVERIFIED** | Standalone failsafe RTL is selected and block-design connections now include heartbeat, relays, estop_ok and alarm_force; xsim/Vivado simulation/synthesis NOT RUN. |
| C-24 | **UNVERIFIED** | Shared `TOOL_VERSION=2024.2` is configured; actual Vivado/Vitis/PetaLinux build is NOT RUN. |
| C-25 | **UNVERIFIED** | Installer source disables old gpio-agent; target board service/boot ordering NOT RUN. |
| C-26 | **BLOCKED-OWNER** | Sensor datasheet/register map, bus electrical details and board wiring are required. |

---
## Fix 11 current delta (supersedes older Fix 10 counts for changed rows)

`docs/SETTINGS_MAPPING.md` is authoritative for the exact Contract-E subset. The five settings gaps reported after Fix 10 are now implemented and covered by tests. The broader Contract-E document still has unsupported fields; see the mapping document before assuming every contract key is active.

| ID | Fix 11 current status | Current evidence / blocker |
|---|---|---|
| C-1 | **UNVERIFIED** | GAS harness 146/146 and static website contract 12/12 pass. Browser jsdom and live website-to-Google deployment not run. |
| C-2 | **OK (mock)** | Structured errors/roles covered by GAS harness 146/146; browser DOM role-locking test remains NOT RUN. |
| C-6 | **PARTLY** | The listed Setpoints fields (flock start date, pad temp, RH limits/inhibit, heater offsets, feed schedule, AMF policy, safe bounds) now round-trip to native settings in agent+daemon sim 62/62. Other Contract-E fields remain rejected as listed in `docs/SETTINGS_MAPPING.md`. |
| C-8 | **PARTLY** | Versioned settings delivery/read-back for the implemented field set tested with the real agent and real daemon simulator 62/62; unsupported Contract-E fields and board-driven GEN_STOP remain blocked. |
| C-11 | **PARTLY** | Listed Setpoints fields, version conflict, merge, clamping, unknown-key rejection and reverse serialization tested in real agent/daemon simulator 62/62; full Contract-E parity is not claimed. |
| C-13 | **OK (sim only)** | HMI mock 55/55 and HMI + daemon simulator 51/51. Physical UART panel remains unverified. |
| C-14 | **OK (loopback only)** | Clean ETH_CTRL build with strict warnings and loopback 9/9. Target PHY/link and Modbus TCP are not implemented/verified. |
| C-15 | **OK (host sim)** | HTTP API 273/273, including source token mapping, caller-source spoof rejection and oversized document rejection. |
| C-16 | **OK (host sim)** | Main daemon suite 364/364; HAL 11/11; storage 51/51. |
| C-17 | **OK (host build)** | One active daemon tree; `test-fast` passes. `C_daemon/` is historical/read-only. |
| C-18 | **OK** | Core 94/94. |
| C-19 | **OK (sim)** | Alarm/power/feed suites 46/46; scheduled feed start and safe M1/M4 stop covered by main integration suite. |
| C-20 | **UNVERIFIED** | Host daemon simulation only; PL heartbeat and failsafe not tested on FPGA hardware. |
| C-21 | **UNVERIFIED** | Simulation output map only; no physical output read-back or relay bench test. |
| C-22 | **BLOCKED-OWNER** | Requires actual XSA, MYIR preset, verified pin map and AXI addresses. |
| C-23 | **UNVERIFIED / BLOCKED-OWNER** | RTL testbench NOT RUN (no Icarus/Verilator/Vivado/XSim); production contactor reset parameter requires owner-confirmed polarity. |
| C-24 | **UNVERIFIED** | Tool version source set to 2024.2; no Vivado/PetaLinux target build in this environment. |
| C-25 | **UNVERIFIED** | Installer changes exist; target boot service ordering not tested on hardware. |
| C-26 | **BLOCKED-OWNER** | Sensor datasheet/register map and bus wiring still required. |

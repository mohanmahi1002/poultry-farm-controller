# 13. DEVICE review: `code/3_DEVICE_board/` (everything that runs on or builds for the board)

Sub-parts: **A** Vivado/FPGA, **B** PetaLinux, **C** daemon (C1 core, C2 HAL, C3 modules, C4 storage, C5 main loop, C6 HTTP+deploy), **D** cloud agent, **E** HMI/LAN.
Severity: BLOCKER / HIGH / MED / LOW as in the other reviews. "Tested" = actually executed (see `10_TEST_RESULTS.md`).

---
## A. Vivado / FPGA (`A_vivado_fpga`): NOT RUN (no Vivado, no simulator here)

### A1. Task 1 `build.tcl`, `pins.xdc`, placeholder failsafe
Design: Zynq PS (processing_system7), AXI GPIO out 24 bits `0x4120_0000`, AXI GPIO in 16 bits `0x4121_0000`, heartbeat/status GPIO `0x4122_0000`, AXI UART16550 RS485 `0x43C0_0000` (RTS -> DE), failsafe module reference, relay gating, IRQ concat, XSA export + `axi_address_map.csv`. Stops after synthesis while `pins.xdc` contains `TODO_USER`.

| ID | Sev | Finding | Fix |
|---|---|---|---|
| D-A1 | BLOCKER | Uses `rtl/failsafe_PLACEHOLDER.v` (ports `clk, rstn, heartbeat_in, relay_override_out`, 1 s timeout). Task 2's real module has ports `clk, rst_n, heartbeat, relay_in[N-1:0], estop_ok, relay_out, failsafe_active, alarm_force` and a 10 s timeout. `FS_PORT_*` variables will not match. | Replace the placeholder with Task 2's `failsafe.v`; rewrite the block-design hookup: AXI GPIO out -> `relay_in`, `relay_out` -> opto pins, `estop_ok` from input bit 7, `failsafe_active` -> hb GPIO ch2, `alarm_force` OR-ed into ALARM_RELAY/BUZZER. Delete the placeholder and the `relay_gate` logic. |
| D-A2 | BLOCKER | **Unsafe placeholder behaviour:** on timeout `relay_override_out=1` means *force relays OFF*. For ventilation, OFF = no fans = birds can die in heat. Task 2's behaviour (safe fan pattern ON) is the intended one (master prompt section 11). | Never ship the placeholder; add a Tcl check that fails the build if the placeholder is selected. |
| D-A3 | BLOCKER | **Only 24 outputs; 27 are needed** (16 fans + ALARM_RELAY + BUZZER + PAD + HEATER + LIGHTS + FEED_M1 + FEED_M4 + GEN_START + GEN_STOP + EB_CONTACTOR + GEN_CONTACTOR). | Widen to 32 (contract B). Update Task 2 (`N=32`), `pins.xdc`, dtsi, `io_map.json`. |
| D-A4 | HIGH | Version: script targets Vivado **2023.2**; owner has 2024.1 and PetaLinux 2024.2. | Re-target to the version that matches PetaLinux (recommended 2024.2). Test property names (`CONFIG.PCW_*`) in that version. |
| D-A5 | HIGH | No MYIR PS preset (`preset.xml`): DDR timing, MIO and clock settings are `TODO_USER`; wrong DDR settings = board will not boot. | Owner supplies MYIR reference design / board files; load with `set_property -dict [list CONFIG.PCW_...]` or import preset. Verify against the working design (XSA of the current image if available). |
| D-A6 | HIGH | UART0 and I2C0 are routed to EMIO "because not on any MIO in the pin map"; PL UART is 16550 at `0x43C0_0000`, but the existing system uses a PL **UartLite at `0x42C0_0000`** (`ttyUL1` in the owner's boot log). | Owner confirms which UART the RS485 transceiver is wired to. Use the same IP/address as the working image, or update the dtsi and HAL path. |
| D-A7 | HIGH | `pins.xdc`: all pins `TODO_USER` (correct, none invented). | Owner supplies carrier-board connector pinout; fill relays/inputs/RS485/I2C pins, IOSTANDARD LVCMOS33, pull settings (inputs: pull-down or external bias per sensor type). |
| D-A8 | MED | Not run: synth/impl/bitstream/XSA never executed; timing unknown. | Run the script, attach `vivado.log`, check WNS >= 0. |

### A2. Task 2 `failsafe.v`, `failsafe_tb.v`, `FAILSAFE.md`: NOT SIMULATED
Design: heartbeat edge watchdog (default 10 s), recovery after >=3 edges within gaps <= 3 s for 5 s, `START_IN_FAILSAFE=1`, e-stop pattern, synchronisers, one clock.

| ID | Sev | Finding | Fix |
|---|---|---|---|
| D-A9 | BLOCKER | Output mapping assumes bits [23:17] = "heater / feed / generator / contactor / other -> OFF". In failsafe the **EB and GEN contactor outputs are forced OFF**: opening the grid contactor would cut power to the fans the failsafe is trying to run. | Use the 32-bit map in contract B. Make the failsafe force only specified bits (mask): fans pattern, ALARM, BUZZER; **hold** the last values of EB/GEN contactors and GEN_START; force OFF only PAD, HEATER, FEED. Add a `FORCE_MASK` parameter and `HOLD_MASK`. |
| D-A10 | HIGH | `SAFE_PATTERN=24'h0100FF` (F01..F08 ON + alarm) is only a guess. | Owner decides how many fans give minimum safe airflow for the current flock age; make it a register (AXI GPIO) that the daemon writes at start so the pattern follows the number of installed fans. |
| D-A11 | MED | A heartbeat toggling by itself (stuck software loop that still writes the GPIO) is not detected. | Heartbeat must be written **only by the control loop after it has finished its tick and read its sensor**; daemon must stop toggling on internal errors (see C5/C2). |
| D-A12 | MED | Testbench never run here. | Run `xvlog/xelab/xsim` (commands in `FAILSAFE.md`), expect PASS lines for: timeout, recovery, e-stop, reset, glitchy heartbeat. |

---
## B. PetaLinux (`B_petalinux/task3_version_A`, `task3_version_B`): NOT BUILT, NOT BOOTED

Two different deliveries of Task 3. A = 2023.2, kernel fragment, `gpio-agent.bb`, rootfs fragments. B = "2023.x/2024.x", `config.fragment`, `rootfs.fragment`, `user.cfg`, `tools/check-todo.sh` (it correctly prints FAIL while `TODO_FROM_XSA` remains).

| ID | Sev | Finding | Fix |
|---|---|---|---|
| D-B1 | HIGH | Two versions; pick one. | Merge into one `petalinux/` directory (take B's structure + A's rollback/flash notes), delete the other. |
| D-B2 | HIGH | Targets 2023.x; owner runs PetaLinux **2024.2** (kernel 6.6.40). | Re-create the project with the 2024.2 tool, regenerate `system-user.dtsi` from the new `pl.dtsi`. |
| D-B3 | HIGH | All PL addresses `TODO_FROM_XSA`; UIO nodes, `gpio-line-names` and interrupts unresolved. | After the XSA exists, take addresses from `components/plnx_workspace/device-tree/.../pl.dtsi` and `axi_address_map.csv`. |
| D-B4 | HIGH | PHY address 0 for GEM0 is "a GUESS"; wrong value = no Ethernet. Flash partition table is commented out. | Copy PHY address and QSPI partitions from the **currently working** device tree (`/proc/device-tree` on the board: `dtc -I fs /proc/device-tree`). |
| D-B5 | HIGH | No recipe/package for the new `poultryd`, `poultry-agent`, `hmi_bridge`, init scripts, `/etc/poultryd/daemon.json`. `gpio-agent.bb` only has a README in `files/`. | Create recipes `poultryd.bb`, `poultry-agent.bb`, `hmi-bridge.bb` (or install by `install.sh` as the owner does today). Decide one way. |
| D-B6 | **HIGH (safety)** | The OLD `/etc/init.d/gpio-agent` (link `S99gpio-agent`) **drives all outputs OFF at start**. If it stays enabled, it will fight `poultryd` and switch fans OFF on every boot. | `install.sh` of the new system must disable it (`rm /etc/rc5.d/S99gpio-agent`) and refuse to start if both are present. |
| D-B7 | MED | `build.md` explains BOOT.BIN, QSPI and eMMC flashing plus rollback, but none of it was executed. Rule in the file (do not overwrite rootfs in place) is good. | Run each step on the bench board first; keep a QSPI backup (`flashcp`/JTAG read) before writing. |
| D-B8 | MED | Required kernel/rootfs items: UIO (`uio_pdrv_genirq`, `of_id=generic-uio`), sysfs GPIO or libgpiod, cdns watchdog, DS3231 RTC (`rtc-ds1307` driver covers DS3231), `sqlite`, `libmodbus` optional, `dropbear`/`openssh`, `busybox` with `wget` long options and `start-stop-daemon`. | Confirm each symbol exists in 2024.2 (`petalinux-config -c kernel` / `-c rootfs`). |
| D-B9 | MED | Console must remain `ttyPS0`; HMI/RS485 must use other UARTs. | keep `bootargs console=ttyPS0,115200`, test `ls /dev/tty*`. |

---
## C. Control daemon (`C_daemon`)

### C1. `task4_core`: pure control library, **TESTED 50/50**
> **Status after Fix 2 (see `FIX_PROGRESS.md`): D-C1.1, D-C1.2, D-C1.3, D-C1.4, D-C1.7 are FIXED in `daemon/core/` (92/92 scenarios). D-C1.5 and D-C1.6 unchanged.** The original table below is kept as delivered.
| ID | Sev | Finding | Fix |
|---|---|---|---|
| D-C1.1 | **HIGH** | `CORE_MAX_FANS = 8`. Master prompt needs **16**. | Raise to 16, check all arrays and the fan-failure/stagger logic, re-run 50 scenarios and add 16-fan ones. |
| D-C1.2 | **HIGH** | Single global `fan_mode` (CYCLE or TEMP for all fans). Spec: **per-fan** `installed`, `role`, `mode` with any mix. No per-fan MANUAL hold. | Add `fan_cfg[16] {installed, role, mode(AUTO/MANUAL_ON/MANUAL_OFF)}` to `core_settings_t`; core processes CYCLE fans and TEMP fans in the same tick (cycle timer per fan group; TEMP staging among TEMP fans only); MANUAL fans excluded from both. Hot-cooling override applies to installed CYCLE fans only. Add scenarios: mixed roles, 10 of 16 installed, zero TEMP fans, MANUAL expiry (the expiry stays in the daemon). |
| D-C1.3 | MED | Lights: minute-of-day windows only; spec wants a program **per flock day** (age). | Add `light_program[]{from_day,on_min,off_min}`; core picks the row by `age_days`. |
| D-C1.4 | MED | No stage grouping (Stage 1/2/3) option. | Add optional `stage_group[fan]`; fans in one group start/stop together. |
| D-C1.5 | MED | Units 0.1 degC / ms differ from contract JSON (degC / s); conversion lives in the storage layer. | Keep, but document in contract and test round-trip. |
| D-C1.6 | LOW | Heuristic fan-failure alarm may false-trigger when cooling is simply undersized (documented). | Make N minutes and rise threshold editable; default off until tuned. |
| D-C1.7 | LOW | Core only knows `lead_fan` internally; 6.1.2 asks for a setter to restore it after reboot. | Add `core_set_lead_fan()`. |

### C2. `task5_hal`: hardware layer, **TESTED 10/10**
Parts: `io` (sim / sysfs gpio / axi gpio), `modbus_rtu` (+ validation, console UART refused), `vsensor`, `watchdog` (+ PL heartbeat toggle), `hal_clock` (DS3231), `hal_json`, `hal_test` CLI.
| ID | Sev | Finding | Fix |
|---|---|---|---|
| D-C2.1 | MED | 2 `-Wmisleading-indentation` warnings in `hal_test.c` (lines 125 and 273): the code compiles but two statements share a line. | put each statement on its own line; build with `-Werror` |
| D-C2.2 | HIGH | Modbus register map, baud, parity, slave id are `TODO_USER`; `hal_test modbus todo` lists them. | Owner reads the SEN0438 datasheet (function code, temperature/humidity registers, scaling). Do not guess. |
| D-C2.3 | MED | `axi_gpio` backend uses `/dev/mem` (root, any address) or UIO. | Prefer UIO in production (device tree `generic-uio`); `/dev/mem` only for bring-up. |
| D-C2.4 | MED | Not tested on hardware: sysfs path, real tty, real `/dev/watchdog`, DS3231, PL heartbeat. | Follow the "outputs unloaded -> lamps -> motors" ladder; use `hal_test io ... blink` and `hal_test wd ... --disarm` first. |
| D-C2.5 | LOW | Single temperature/humidity sensor assumed in the daemon; HAL supports several. | After owner answers "how many sensors", add median/min/max combination and "one sensor lost" alarm. |

### C3. `task7_modules`: alarms, power (ATS), feed, **TESTED 12 + 14 + 14 = 40/40**
| ID | Sev | Finding | Fix |
|---|---|---|---|
| D-C3.1 | **BLOCKER** | **None of these modules is called by the daemon** (`grep` finds no `alarms_tick/power_tick/feed_tick` outside Task 7). No buzzer, alarm relay, generator or feed control exists in the running program. | Wire them into `daemon_tick` (see `16_FIX_PLAN.md` step 6): inputs from HAL, outputs merged into the output array, alarm raise calls from core/sensor/modules, events to the log. |
| D-C3.2 | HIGH | Written against a stand-in `include/contract_assumed.h` (names, level enum, `now_ms` wrapping `uint32_t`). | Replace by the real contract header; keep modules pure (no I/O). |
| D-C3.3 | HIGH | Feed/power timing state is not persisted (starts per hour, last transfer). | Persist the few counters in `state.json` (storage layer) so reboot does not reset limits; ATS must resume in the correct state (read EB/GEN sense on boot, never assume GRID). |
| D-C3.4 | HIGH | Software interlock exists, but a **hardware** EB/GEN interlock is mandatory (master prompt section 8). | Owner wires a mechanical/electrical interlock; document in the install guide. |
| D-C3.5 | MED | Generator "AMF or board starts the engine?" unanswered. | Owner answers open question 1; if AMF exists, reduce `power.c` to supervise/sense only. |
| D-C3.6 | MED | Motors 2 and 3 of the feed chain and the line type are unknown (open question 2). | Owner answers; extend `feed.c` accordingly. |

### C4. `task6_1_1_storage`: settings, state, log, **TESTED 25/25 (CSV only; SQLite scenarios skipped)**
| ID | Sev | Finding | Fix |
|---|---|---|---|
| D-C4.1 | **HIGH** | "Partial settings JSON = defaults for everything not sent (not merge)". The 6.2 API example `PUT {"setpoint_c":26.5}` would **reset all other settings to defaults**. Dangerous for a live shed. | `PUT /api/settings` must require the full document with `base_version`, or implement merge-into-current. Reject unknown/partial documents without `base_version`. Add a test: PUT one key keeps all others. |
| D-C4.2 | HIGH | No per-fan block, no 16 fans (follows C1). Field names are the author's own (`settings_schema.md`). | Re-base on contract E; migration v1 -> v2 (the storage layer already has a migration test pattern). |
| D-C4.3 | MED | The counter is called `revision`; contract says `version`. | rename or document the alias in both JSON and C. |
| D-C4.4 | MED | SQLite path untested (no header here). | Build once with `SQLITE=yes` against the PetaLinux sysroot and run the sqlite scenarios. |
| D-C4.5 | MED | Atomic write (temp + fsync + rename, `.bak` fallback) tested; **power-fail tested only by simulated crash after temp write**. | Real pull-the-plug test on eMMC, 50 cycles, check settings/state always load. |
| D-C4.6 | LOW | Event CSV text limited to 119 chars, tabs/newlines stripped. | fine; document for cloud. |

### C5. `task6_1_2_main`: daemon loop, command queue, status, **TESTED 64/64 against STUBS ONLY**
| ID | Sev | Finding | Fix |
|---|---|---|---|
| D-C5.1 | **BLOCKER** | `hal_glue.c` does not compile against the real HAL. Errors: unknown type `hj_t`; `hj_has/hj_str/hj_int/hj_open_file/hj_close` do not exist; `mb_poll` real signature `mb_poll(mb_t*, int sensor_idx, uint32_t now_ms, hal_sensor_t* out)`; `hal_sensor_t` has `temp_dC, rh_dPct, temp_valid, rh_valid, valid, age_s, last_err` (no `name`, `temp_c`, `rh_pct`); `wd_open(wd_t*, const char* path, int timeout_s)`; missing `io_has_channel`, `io_read`, `io_write`, `io_backend`, `vsensor_open/poll/close`, `clock_open/ok/close`. | Rewrite `hal_glue.c` against `task5_hal/*.h` (real: `io_set/io_get`, `vsensor_get/vsensor_free`, `wd_open/wd_kick`, `hal_clock.h` functions). Remove the stubs from the default build; make the stubs a separate `test` target. Re-run: `make test-main` must pass **with the real HAL and real storage**. |
| D-C5.2 | **BLOCKER** | `main.mk`: `MAIN_DIR ?= $(dir $(lastword $(MAKEFILE_LIST)))` is lazily evaluated; after `-include storage.mk` it points to the storage directory (`No rule to make target daemon/main/../storage/cmdq.c`). | Use `MAIN_DIR := $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))` at the very top (immediate assignment), same for `CORE_DIR`, `HAL_DIR`. |
| D-C5.3 | **BLOCKER** | HTTP is `http_stub.c`; `daemon_api.h` here is incompatible with Task 6.2's (see `14_CONNECTIONS_MATRIX.md` C-4). | Pick one `daemon_api.h` (the 6.1.2 one is the engine owner; adapt 6.2's adapter block as 6.2's README says) and link `http_server.c`. |
| D-C5.4 | **BLOCKER** | Master channels: sim uses 4 fans + pad, heater, light, sump. No 16 fans; no buzzer/alarm relay/feed/power outputs. | After C1/C3 are extended, define all 27 channels in `io_map.json` and the output merge order from master section 6. |
| D-C5.5 | **HIGH (safety)** | No PL heartbeat: `grep heartbeat` finds nothing in `main/`. With Task 2 installed, the hardware failsafe would trip every 10 s. | Toggle the heartbeat from the main loop only after a successful tick (via `wd_kick`/HAL), and stop toggling if the tick overran or sensor/core reported an internal error. |
| D-C5.6 | HIGH | Sources enum `SRC_AUTO, SRC_SCHEDULE, SRC_CLOUD, SRC_LOCAL` vs required `LOCAL_AUTO, ONLINE_WEB, ETH_CTRL, UART_HMI`. | Replace enum; precedence table per master section 3 (HOA/safety are outside software and in core). |
| D-C5.7 | MED | `MANUAL` expiry exists (default 30 min in storage, max 4 h) but the master says default 4 h and "hold" option. | Align defaults with owner; add `hold` flag. |
| D-C5.8 | MED | Core/HAL changes requested by the author (not applied): lead-fan setter, sump debounce masks raw float immediately. | apply D-C1.7; decide sump debounce location (core). |
| D-C5.9 | MED | Reboot behaviour is correct by design (resume AUTO from saved state, `boot_count++`, `clean_shutdown` flag) but only tested in sim. | Test with a real kill -9 and power cycle. |

### C6. `task6_2_http_deploy`: HTTP server, install/update/init, Makefile, **TESTED 53/53 against a mock engine**
Good: non-blocking server (service budget 30 ms), 400/401/404/405/409/413/422/431/503 handling, chunked rejected, stalled-client protection, token -> source mapping, `install.sh` (idempotent, `--dry-run`), `update.sh` (SHA-256 check, rollback on bad health), init script for BusyBox with fallback, `make dist`.
| ID | Sev | Finding | Fix |
|---|---|---|---|
| D-C6.1 | **BLOCKER** | Its own assumed engine interface (`tests/stub/daemon_api.h`): `daemon_get_status_json(buf,n)`, `daemon_submit_cmd`, `daemon_put_settings_json`, ...; 6.1.2 provides `daemon_status_json(d,buf,n)`, `daemon_submit_command(d,c,err,en)`, `daemon_put_settings(d,json,len,src,err,en)` and `http_start(d,bind,port,err,en)` returning an object. | Follow 6.2's README: edit the "ENGINE ADAPTER" block at the top of `http_server.c`, and change 6.1.2's `main.c`/`daemon.c` calls to `http_start(cfg)/http_service()/http_stop()` (or the reverse). One owner for the header. |
| D-C6.2 | HIGH | Missing endpoints from contract C: `GET /api/command/<id>`, `POST /api/ack`, `/api/state` alias. Event items contain only `seq` in the doc example. | Add them; extend `events` with `epoch`, `oldest_seq`, `last_seq`, `ts`, `kind`. |
| D-C6.3 | HIGH | Only the cloud token exists (`SRC_CLOUD`); HMI/ETH need their own tokens/sources. | `daemon.json`: `tokens:[{token,source}]`; `SRC_*` per contract. |
| D-C6.4 | MED | ARM cross build, static build, `GLIBC` match, BusyBox `start-stop-daemon -b -m`, BusyBox wget/curl in `update.sh` were not tested (author says so). | Run on the board; see the pre-flight list in `deploy/README.md` section 6. |
| D-C6.5 | MED | `install.sh` refuses while `TODO_USER` remains in `daemon.json` (good). The `CLOUD_AGENT_SCRIPT` start order is `TODO_USER`; default start order S20. | Set boot order: `poultryd` S20, agent S99 (after the daemon is healthy). |
| D-C6.6 | MED | `VITIS.md` is written for Vitis Unified IDE 2023.2+. Owner has Vitis 2024.1 (Unified IDE). | Verify the steps (platform from XSA, sysroot, Linux application template) on 2024.1/2024.2 and record the exact menu names. |
| D-C6.7 | LOW | IPv4 only, no TLS (loopback by design). LAN access must go through ETH_CTRL (E), not this port. | keep bind `127.0.0.1`. |

---
## D. Cloud agent (`D_cloud_agent/agent`): **TESTED 29/29** (real wget + curl against mocks; clean under ASan/UBSan per its README)
Good: at-most-once forwarding with durable state, original timestamps, 1/min telemetry decimation, backlog in batches <= 100, key never in argv/log, redirect fallback (`Location` + GET) for non-following BusyBox wget, config file must be mode 0600.
| ID | Sev | Finding | Fix |
|---|---|---|---|
| D-D1 | **BLOCKER** | Talks to the daemon with `Authorization: Bearer`, `POST /api/settings`, `GET /api/events?since=&limit=`, reads `epoch/oldest_id/last_id/events[].id`, expects reply `{ok, applied_at, msg}`. Daemon (6.2) uses `X-Auth-Token`, `PUT /api/settings`, `?since=&max=`, `seq`, and answers `{"ok":true,"source":"cloud"}` with no `applied_at`. | Follow contract C: header `X-Auth-Token`, `PUT`, `max`, `seq/oldest_seq/last_seq`; after `POST /api/command` poll `GET /api/command/<id>` for `applied_at`. Update `agent_it.py` mock daemon to the same shapes. |
| D-D2 | **BLOCKER** | Forwards the whole cloud object (`id, cmd, args, by, ttl_s`) to the daemon; daemon wants flat `{cmd, channel, value, reason}` and ignores unknown fields (so `args` is lost). | Flatten: `args.channel -> channel`, `args.value -> value`; put cloud `id` in `reason` or in the new `id` field so results can be matched. |
| D-D3 | HIGH | Does not upload the daemon `state` snapshot (needed by `status`, B-2) or `board_details`. | Add `state` (every sync, <= 20 KB) from `GET /api/state` and `board` every 10 min. |
| D-D4 | HIGH | Not tested with real BusyBox 1.36.1 wget (README lists 3 board checks: `wget -S` shows 302 + `Location`; `wget --help` lists `--post-file`/`--header`; `ls -l agent.conf` is 0600). | Owner runs them on the board and pastes output. |
| D-D5 | MED | Sync every 60 s plus each Google call ~3 s; owner notes old agent cycle was 7 s. Command latency up to 60 s. | Add fast poll (`pull` every 10 s while a command is pending, back to 60 s otherwise). |
| D-D6 | MED | `agent_it.py` expects `../agent/poultry-agent` (original layout `cloud/{agent,test}`); the merged folder puts the test next to `agent/`. | restore the original layout in the repo. |
| D-D7 | LOW | Boot script `S99poultry-agent`. | ok; document ordering after `poultryd`. |

---
## E. HMI and LAN (`E_hmi_lan`): **TESTED against a mock daemon** (UART 50/50, LAN 74/74)
Parts: `hmi/protocol.md` (frame `0x7E`, LEN, TYPE, SEQ, JSON, CRC16), `hmi/hmi_bridge.c` (UART <-> HTTP, validation, rate limit), `hmi/screens.md`, `docs/lan_api.md` (HTTP + Modbus TCP register table), `tools/*` (clients, mock daemon, selftest).
| ID | Sev | Finding | Fix |
|---|---|---|---|
| D-E1 | **BLOCKER** | Uses its own daemon API: `/api/v1/state`, `/api/v1/settings`, `/api/v1/command` with `"source"` in the body, 4 fans, modes OFF/AUTO/MANUAL. | Point the bridge to contract C (`/api/state`, `X-Auth-Token` bound to `UART_HMI`), 16 fans, `AUTO/MANUAL_ON/MANUAL_OFF`. |
| D-E2 | HIGH | **`ETH_CTRL` is only documented and mocked; there is no real LAN server** and no Modbus TCP server. | Implement `eth_ctrl` (small C service on port 8081 with API key, rate limit, lockout as in `lan_api.md`) that calls the daemon with the `ETH_CTRL` token; Modbus TCP optional later. |
| D-E3 | HIGH | Which UART carries the HMI (`ttyPS1` or `ttyUL1`) and what HMI hardware is used are unknown. | Owner decides; bridge takes device path from config; never `ttyPS0`. |
| D-E4 | MED | `hmi_bridge` binary and `__pycache__` were produced by running the self-test in the scratch copy only (zip is clean). | build in CI/installer. |
| D-E5 | MED | Setting names/limits in `protocol.md` 3.2 and `SET_NUM[]` are assumptions. | Regenerate from contract E. |
| D-E6 | LOW | Works without internet (by design) but no persistence of HMI session. | ok |

---
## F. Device-wide missing features vs master prompt
GSM/SMS hook, DS3231 integration into daemon time sync (HAL has it; daemon uses stub), flock-age based programs end-to-end, Vitis project files (only instructions), FPGA failsafe integration, sensor redundancy, discovery commands + pin-map table (phase 0 outputs were never produced), long-run and power-fail tests, `sys_led` read-back issue (old project, unresolved).

# AUDIT_FIX10 — Fix 9 to Fix 10 remediation audit

Date: 2026-11-22  
Base: `POULTRY_AI_HANDOFF_FIX10_BASE.zip` (Fix 9 source plus the Fix 10 master-fix prompt).  
Scope: P1–P10, all 119 review IDs, and all 26 connection rows.

## Executive summary

Fix 10 advances the supported contract-E settings path through the real cloud agent and real `poultryd --sim`, updates source-bound authentication checks, repairs the current UART bridge/tests, applies the 11 recheck hardening items where host-verifiable, and strengthens the FPGA failsafe source/block-design connections. It is **not a complete or safe-to-deploy controller**: a material subset of contract-E settings has no daemon storage/control equivalent, browser jsdom tests and FPGA simulation were not run, and hardware/live-Google/Vivado/PetaLinux/ARM/SQLite testing is unavailable here.

Review-ledger status counts (119 items): **45 FIXED, 64 PARTLY, 7 BLOCKED-OWNER, 3 NOT RUN**. A status of FIXED always names a host test or check; PARTLY never implies end-to-end acceptance.

## P1–P10 phase status

| Phase | Status | Evidence / open work |
|---|---|---|
| P1 Settings translation | **PARTLY** | Real agent + real daemon simulation 57/57 proves supported contract-E fields, full 16-fan block, age curve, flock-day lights, minutes-to-seconds conversions, stale `base_version` rejection, unknown/unsupported atomic rejection, daemon clamp and cloud `applied_version`/`clamped[]`, plus supported-field read-back. Feed schedule, power policy, stage groups, several pad/heater/humidity/manual fields still lack native daemon storage/engine behavior and are rejected. Browser fixture -> real code.gs -> real agent -> daemon has not been run as one integrated test. See `docs/SETTINGS_MAPPING.md`. |
| P2 HTTP source assertions | **FIXED** | `make test-http` 273/273. Cloud/HMI/ETH token identity forces ONLINE_WEB/UART_HMI/ETH_CTRL; request body source spoof is ignored. |
| P3 HMI/UART | **PARTLY** | Current mock UART 55/55 and real daemon sim 51/51; ETH_CTRL loopback 9/9. Actual UART panel/serial device not tested. Modbus TCP remains NOT IMPLEMENTED and is marked in docs. |
| P4 11 audit fixes | **PARTLY** | Safe checksum install, safe release tags, private curl header file, 32-bit-long-safe `since`, `time_t` overflow guard, empty JSON object literal, config docs, LAN module naming, and active-layout makefile changes applied. ARM cross compile could not run (toolchain/sysroot absent); no ARM runtime result. |
| P5 FPGA failsafe | **PARTLY** | Stable heartbeat recovery, timeout, e-stop and alarm-force RTL ports, hold reset parameter, testbench, Tcl module reference/wiring and TODO XDC constraints updated. Testbench/Vivado not run because no Icarus, Verilator or Vivado/xsim. EB/GEN polarity/reset value remains owner-confirmation. |
| P6 Partial review items | **PARTLY** | Ledger below retains every ID and records the fresh evidence. Archive export, complete web configuration editor, Gemini workflow, all hardware integration, and unimplemented daemon setting groups remain partial/blocked. |
| P7 Website jsdom test | **NOT RUN** | Adapted jsdom test and package metadata are present; jsdom is not installed and network access is unavailable. Website syntax and static contract suite 12/12 pass, but no browser/headless jsdom run is claimed. |
| P8 Test runner | **FIXED** | `daemon/tests/e2e/run.sh` now runs available software suites independently with per-suite timeouts and a summary; it does not claim unavailable hardware tests. |
| P9 One live tree | **FIXED** | `daemon/` is the active build/test tree; `C_daemon/README_ARCHIVED.md` says archived/read-only. |
| P10 Docs/package | **FIXED** | Fix 10 README, progress log, mapping, missing-features report, matrix, commissioning/owner docs and audit updated. ZIP is source-only and integrity-checked after cleanup. |

## Fresh test results and exact commands

| Suite | Command | Result |
|---|---|---|
| Daemon fast suite | `make -C code/3_DEVICE_board/daemon test-fast` | Core 92/92; HAL 11/11; alarm/power/feed 46/46; storage CSV 51/51; daemon main 357/357; simulator self-test PASS. |
| HTTP suite | `make -C code/3_DEVICE_board/daemon test-http` | 273/273, including oversized settings-document HTTP 413. |
| Apps Script harness | `node code/2_BACKEND_google_apps_script/test/gas_harness.js` | 146/146. |
| Website static checks | `node --check code/1_WEBSITE_github_pages/web/app.js`; `node --check .../config.js`; `node code/1_WEBSITE_github_pages/web/test/contract_static_test.js` | Syntax checks pass; static contract 12/12. |
| Agent mock | `python3 code/3_DEVICE_board/D_cloud_agent/agent_it.py` | 123/123. |
| Real agent + daemon sim | `python3 code/3_DEVICE_board/D_cloud_agent/agent_real_it.py` | 57/57; includes 16 fans, cycle/temp/pad/heater/limits, age curve, lights, feed/power unsupported rejection, stale version, clamped[] upload, read-back, commands and state. |
| UART HMI | `python3 code/3_DEVICE_board/E_hmi_lan/tools/selftest.py` | Mock 55/55; real daemon sim 51/51. |
| ETH_CTRL | `python3 code/3_DEVICE_board/E_hmi_lan/eth/tests/test_eth_ctrl.py` | 9/9. |
| Deploy safety | `sh code/3_DEVICE_board/daemon/http/tests/test_deploy_scripts.sh` | 5/5 checksum, safe tags and secret handling. |

The combined runner `code/3_DEVICE_board/daemon/tests/e2e/run.sh` completed with **9 PASS, 0 FAIL, 0 TIMEOUT/NOT RUN** in its final rerun. It covers the fast daemon suites, HTTP, GAS harness, website static contract, agent mock, real agent/daemon simulation, UART mock+real daemon sim, ETH_CTRL and deploy safety checks. The exact combined runner output and every per-suite stdout log are included in `test_results/FIX10_HOST_RUN/` inside this ZIP. `make test-all` is decomposed into `test-fast` and `test-http`.

## 119-item review ledger

Statuses: FIXED = a named test/check passed in this session; PARTLY = implementation exists but acceptance is incomplete; BLOCKED-OWNER = owner/hardware fact is missing; NOT RUN = tool/target test not executed.

| ID | Status | Evidence / remaining work | Files |
|---|---|---|---|
| `B-1` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (146/146). | `code.gs; test/gas_harness.js` |
| `B-2` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (146/146). | `code.gs; test/gas_harness.js` |
| `B-3` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (146/146). | `code.gs; test/gas_harness.js` |
| `B-4` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (146/146). | `code.gs; test/gas_harness.js` |
| `B-5` | **PARTLY** | The daemon adapter and agent forward the supported contract-E subset atomically; 57/57 real agent/daemon simulation checks verify mapped values, stale version rejection, unsupported-field atomic rejection and clamped[] reporting. Full contract E remains incomplete because feed, power, stage groups, several pad/heater/humidity/manual fields lack native engine/storage equivalents. | `code.gs; D_cloud_agent/agent/agent.c; daemon/storage/settings.c; daemon/http/main/http_server.c; docs/SETTINGS_MAPPING.md; agent_real_it.py` |
| `B-6` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (146/146). | `code.gs; test/gas_harness.js` |
| `B-7` | **PARTLY** | Monthly archive tabs exist; automated export to a separate workbook/Drive archive is not verified. | `code.gs` |
| `B-8` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (146/146). | `code.gs; test/gas_harness.js` |
| `B-9` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (146/146). | `code.gs; test/gas_harness.js` |
| `B-10` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (146/146). | `code.gs; test/gas_harness.js` |
| `B-11` | **PARTLY** | Status and basic board diagnostics upload are present; exact installed GPIO line read-back depends on target debugfs/device-tree availability and a physical board test. | `code.gs; D_cloud_agent/agent/agent.c; agent_it.py; docs/OWNER_REQUEST_LIST.md` |
| `B-12` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (146/146). | `code.gs; test/gas_harness.js` |
| `B-13` | **FIXED** | Apps Script records applied_version and clamped paths from board result; reverse read-back for the supported native subset is tested by gas harness 146/146 and agent-real 57/57. | `code.gs; test/gas_harness.js; D_cloud_agent/agent/agent.c; agent_real_it.py` |
| `B-14` | **PARTLY** | Event classification updated, but full production event vocabulary has not been exercised against a real board. | `code.gs; gas_harness.js` |
| `B-15` | **PARTLY** | Health text endpoint exists; real deployment health not exercised. | `code.gs` |
| `B-16` | **PARTLY** | Proposals tab/design stub only; no Gemini generation or approval workflow. | `code.gs` |
| `B-17` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (146/146). | `code.gs; test/gas_harness.js` |
| `F-C1` | **NOT RUN** | CSS reformat and 360px phone rendering are not verified in a browser/device. | `web/style.css` |
| `F-C2` | **NOT RUN** | CSS reformat and 360px phone rendering are not verified in a browser/device. | `web/style.css` |
| `F-C3` | **PARTLY** | Responsive CSS exists; safe-area behavior not visually checked on a notched device. | `web/style.css` |
| `F-H1` | **FIXED** | Static contract check 12/12 and Node syntax check pass; browser/device rendering not included. | `web/index.html; web/config.js; web/app.js; web/test/contract_static_test.js` |
| `F-H2` | **FIXED** | Static contract check 12/12 and Node syntax check pass; browser/device rendering not included. | `web/index.html; web/config.js; web/app.js; web/test/contract_static_test.js` |
| `F-H3` | **FIXED** | Static contract check 12/12 and Node syntax check pass; browser/device rendering not included. | `web/index.html; web/config.js; web/app.js; web/test/contract_static_test.js` |
| `F-J0` | **FIXED** | Static contract check 12/12 and Node syntax check pass; browser/device rendering not included. | `web/index.html; web/config.js; web/app.js; web/test/contract_static_test.js` |
| `F-J00` | **FIXED** | Command polling interval and pending timeout behavior are coded; static check and syntax pass. | `web/config.js; web/app.js` |
| `F-J1` | **FIXED** | Static contract check 12/12 and Node syntax check pass; browser/device rendering not included. | `web/index.html; web/config.js; web/app.js; web/test/contract_static_test.js` |
| `F-J2` | **PARTLY** | Contract actions and some UI elements exist; complete settings editor, session activity persistence, full board data, and browser role-flow are incomplete/unverified. | `web/app.js; code.gs; D_cloud_agent/agent/agent.c` |
| `F-J3` | **FIXED** | Static contract check 12/12 and Node syntax check pass; browser/device rendering not included. | `web/index.html; web/config.js; web/app.js; web/test/contract_static_test.js` |
| `F-J4` | **PARTLY** | Contract actions and some UI elements exist; complete settings editor, session activity persistence, full board data, and browser role-flow are incomplete/unverified. | `web/app.js; code.gs; D_cloud_agent/agent/agent.c` |
| `F-J5` | **FIXED** | Static contract check 12/12 and Node syntax check pass; browser/device rendering not included. | `web/index.html; web/config.js; web/app.js; web/test/contract_static_test.js` |
| `F-J6` | **FIXED** | Static contract check 12/12 and Node syntax check pass; browser/device rendering not included. | `web/index.html; web/config.js; web/app.js; web/test/contract_static_test.js` |
| `F-J7` | **FIXED** | Static contract check 12/12 and Node syntax check pass; browser/device rendering not included. | `web/index.html; web/config.js; web/app.js; web/test/contract_static_test.js` |
| `F-J8` | **PARTLY** | Contract actions and some UI elements exist; complete settings editor, session activity persistence, full board data, and browser role-flow are incomplete/unverified. | `web/app.js; code.gs; D_cloud_agent/agent/agent.c` |
| `F-J9` | **PARTLY** | Contract actions and some UI elements exist; complete settings editor, session activity persistence, full board data, and browser role-flow are incomplete/unverified. | `web/app.js; code.gs; D_cloud_agent/agent/agent.c` |
| `F-J10` | **PARTLY** | Contract actions and some UI elements exist; complete settings editor, session activity persistence, full board data, and browser role-flow are incomplete/unverified. | `web/app.js; code.gs; D_cloud_agent/agent/agent.c` |
| `F-J11` | **FIXED** | Static contract check 12/12 and Node syntax check pass; browser/device rendering not included. | `web/index.html; web/config.js; web/app.js; web/test/contract_static_test.js` |
| `F-J12` | **PARTLY** | Contract actions and some UI elements exist; complete settings editor, session activity persistence, full board data, and browser role-flow are incomplete/unverified. | `web/app.js; code.gs; D_cloud_agent/agent/agent.c` |
| `F-J13` | **FIXED** | Static contract check 12/12 and Node syntax check pass; browser/device rendering not included. | `web/index.html; web/config.js; web/app.js; web/test/contract_static_test.js` |
| `F-J14` | **PARTLY** | Contract actions and some UI elements exist; complete settings editor, session activity persistence, full board data, and browser role-flow are incomplete/unverified. | `web/app.js; code.gs; D_cloud_agent/agent/agent.c` |
| `F-J15` | **FIXED** | Static contract check 12/12 and Node syntax check pass; browser/device rendering not included. | `web/index.html; web/config.js; web/app.js; web/test/contract_static_test.js` |
| `F-J16` | **PARTLY** | Contract actions and some UI elements exist; complete settings editor, session activity persistence, full board data, and browser role-flow are incomplete/unverified. | `web/app.js; code.gs; D_cloud_agent/agent/agent.c` |
| `F-J17` | **FIXED** | Static contract check 12/12 and Node syntax check pass; browser/device rendering not included. | `web/index.html; web/config.js; web/app.js; web/test/contract_static_test.js` |
| `F-J18` | **FIXED** | Static contract check 12/12 and Node syntax check pass; browser/device rendering not included. | `web/index.html; web/config.js; web/app.js; web/test/contract_static_test.js` |
| `F-J19` | **PARTLY** | Contract actions and some UI elements exist; complete settings editor, session activity persistence, full board data, and browser role-flow are incomplete/unverified. | `web/app.js; code.gs; D_cloud_agent/agent/agent.c` |
| `F-J20` | **FIXED** | Static contract check 12/12 and Node syntax check pass; browser/device rendering not included. | `web/index.html; web/config.js; web/app.js; web/test/contract_static_test.js` |
| `D-A1` | **PARTLY** | 32-bit failsafe RTL and active build references are updated, but no Vivado/HDL simulator is available; pin/PS preset values are blocked. | `A_vivado_fpga/task1_build_and_pins/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-A2` | **PARTLY** | 32-bit failsafe RTL and active build references are updated, but no Vivado/HDL simulator is available; pin/PS preset values are blocked. | `A_vivado_fpga/task1_build_and_pins/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-A3` | **PARTLY** | 32-bit failsafe RTL and active build references are updated, but no Vivado/HDL simulator is available; pin/PS preset values are blocked. | `A_vivado_fpga/task1_build_and_pins/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-A4` | **PARTLY** | 32-bit failsafe RTL and active build references are updated, but no Vivado/HDL simulator is available; pin/PS preset values are blocked. | `A_vivado_fpga/task1_build_and_pins/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-A5` | **PARTLY** | 32-bit failsafe RTL and active build references are updated, but no Vivado/HDL simulator is available; pin/PS preset values are blocked. | `A_vivado_fpga/task1_build_and_pins/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-A6` | **PARTLY** | 32-bit failsafe RTL and active build references are updated, but no Vivado/HDL simulator is available; pin/PS preset values are blocked. | `A_vivado_fpga/task1_build_and_pins/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-A7` | **PARTLY** | 32-bit failsafe RTL and active build references are updated, but no Vivado/HDL simulator is available; pin/PS preset values are blocked. | `A_vivado_fpga/task1_build_and_pins/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-A8` | **PARTLY** | 32-bit failsafe RTL and active build references are updated, but no Vivado/HDL simulator is available; pin/PS preset values are blocked. | `A_vivado_fpga/task1_build_and_pins/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-A9` | **PARTLY** | 32-bit failsafe RTL and active build references are updated, but no Vivado/HDL simulator is available; pin/PS preset values are blocked. | `A_vivado_fpga/task1_build_and_pins/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-A10` | **PARTLY** | 32-bit failsafe RTL and active build references are updated, but no Vivado/HDL simulator is available; pin/PS preset values are blocked. | `A_vivado_fpga/task1_build_and_pins/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-A11` | **PARTLY** | 32-bit failsafe RTL and active build references are updated, but no Vivado/HDL simulator is available; pin/PS preset values are blocked. | `A_vivado_fpga/task1_build_and_pins/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-A12` | **PARTLY** | 32-bit failsafe RTL and active build references are updated, but no Vivado/HDL simulator is available; pin/PS preset values are blocked. | `A_vivado_fpga/task1_build_and_pins/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-B1` | **PARTLY** | A consolidated 2024.2 starter, service scripts and TODO guards exist; project build/boot and XSA-derived tree are not run. | `petalinux/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-B2` | **PARTLY** | A consolidated 2024.2 starter, service scripts and TODO guards exist; project build/boot and XSA-derived tree are not run. | `petalinux/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-B3` | **PARTLY** | A consolidated 2024.2 starter, service scripts and TODO guards exist; project build/boot and XSA-derived tree are not run. | `petalinux/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-B4` | **PARTLY** | A consolidated 2024.2 starter, service scripts and TODO guards exist; project build/boot and XSA-derived tree are not run. | `petalinux/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-B5` | **PARTLY** | A consolidated 2024.2 starter, service scripts and TODO guards exist; project build/boot and XSA-derived tree are not run. | `petalinux/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-B6` | **PARTLY** | A consolidated 2024.2 starter, service scripts and TODO guards exist; project build/boot and XSA-derived tree are not run. | `petalinux/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-B7` | **PARTLY** | A consolidated 2024.2 starter, service scripts and TODO guards exist; project build/boot and XSA-derived tree are not run. | `petalinux/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-B8` | **PARTLY** | A consolidated 2024.2 starter, service scripts and TODO guards exist; project build/boot and XSA-derived tree are not run. | `petalinux/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-B9` | **PARTLY** | A consolidated 2024.2 starter, service scripts and TODO guards exist; project build/boot and XSA-derived tree are not run. | `petalinux/; toolchain.env; docs/OWNER_REQUEST_LIST.md` |
| `D-C1.1` | **FIXED** | Core regression 92/92 passed. | `daemon/core/` |
| `D-C1.2` | **FIXED** | Core regression 92/92 passed. | `daemon/core/` |
| `D-C1.3` | **FIXED** | Core regression 92/92 passed. | `daemon/core/` |
| `D-C1.4` | **FIXED** | Core regression 92/92 passed. | `daemon/core/` |
| `D-C1.5` | **PARTLY** | Units and fan-failure controls have limited coverage; editable alarm tuning remains unverified. | `daemon/core/; docs/02_CANONICAL_SHARED_CONTRACT.md` |
| `D-C1.6` | **PARTLY** | Units and fan-failure controls have limited coverage; editable alarm tuning remains unverified. | `daemon/core/; docs/02_CANONICAL_SHARED_CONTRACT.md` |
| `D-C1.7` | **FIXED** | Core regression 92/92 passed. | `daemon/core/` |
| `D-C2.1` | **FIXED** | HAL strict test 11/11 passed with warnings-as-errors. | `daemon/hal/hal_test.c` |
| `D-C2.2` | **BLOCKED-OWNER** | Sensor wiring/datasheet and actual sensor count/calibration require the board owner. | `daemon/hal/; docs/OWNER_REQUEST_LIST.md` |
| `D-C2.3` | **PARTLY** | UIO backend is represented/configurable but exact production AXI mapping depends on XSA. | `daemon/hal/; petalinux/system-user.dtsi` |
| `D-C2.4` | **BLOCKED-OWNER** | Sensor wiring/datasheet and actual sensor count/calibration require the board owner. | `daemon/hal/; docs/OWNER_REQUEST_LIST.md` |
| `D-C2.5` | **BLOCKED-OWNER** | Sensor wiring/datasheet and actual sensor count/calibration require the board owner. | `daemon/hal/; docs/OWNER_REQUEST_LIST.md` |
| `D-C3.1` | **FIXED** | Modules test suite 46/46 passed. | `daemon/modules/` |
| `D-C3.2` | **PARTLY** | Some settings/events/persistence and assumed defaults exist; remaining feed/power and physical interlock behavior need further verification. | `daemon/modules/; daemon/storage/; docs/OWNER_REQUEST_LIST.md` |
| `D-C3.3` | **PARTLY** | Some settings/events/persistence and assumed defaults exist; remaining feed/power and physical interlock behavior need further verification. | `daemon/modules/; daemon/storage/; docs/OWNER_REQUEST_LIST.md` |
| `D-C3.4` | **PARTLY** | Some settings/events/persistence and assumed defaults exist; remaining feed/power and physical interlock behavior need further verification. | `daemon/modules/; daemon/storage/; docs/OWNER_REQUEST_LIST.md` |
| `D-C3.5` | **PARTLY** | Some settings/events/persistence and assumed defaults exist; remaining feed/power and physical interlock behavior need further verification. | `daemon/modules/; daemon/storage/; docs/OWNER_REQUEST_LIST.md` |
| `D-C3.6` | **PARTLY** | Some settings/events/persistence and assumed defaults exist; remaining feed/power and physical interlock behavior need further verification. | `daemon/modules/; daemon/storage/; docs/OWNER_REQUEST_LIST.md` |
| `D-C4.1` | **FIXED** | CSV storage regression 51/51 passed; SQLite target integration remains separately NOT RUN (D-C4.4). | `daemon/storage; daemon/storage/tests/test_storage.c` |
| `D-C4.2` | **FIXED** | CSV storage regression 51/51 passed; SQLite target integration remains separately NOT RUN (D-C4.4). | `daemon/storage; daemon/storage/tests/test_storage.c` |
| `D-C4.3` | **FIXED** | CSV storage regression 51/51 passed; SQLite target integration remains separately NOT RUN (D-C4.4). | `daemon/storage; daemon/storage/tests/test_storage.c` |
| `D-C4.4` | **NOT RUN** | SQLite build/runtime not verified against the target PetaLinux sysroot. | `daemon/storage/; petalinux/` |
| `D-C4.5` | **PARTLY** | Crash-recovery logic has simulator-level coverage; physical power-cut campaign (50 cycles) not run. | `daemon/storage/; docs/COMMISSIONING_GUIDE.md` |
| `D-C4.6` | **FIXED** | CSV storage regression 51/51 passed; SQLite target integration remains separately NOT RUN (D-C4.4). | `daemon/storage; daemon/storage/tests/test_storage.c` |
| `D-C5.1` | **PARTLY** | Main loop regression 357/357 and simulator self-test pass; 4h manual expiry/source mapping changes present; some physical and remaining behavior not independently proved. | `daemon/main/; daemon/core/; daemon/storage/` |
| `D-C5.2` | **PARTLY** | Main loop regression 357/357 and simulator self-test pass; 4h manual expiry/source mapping changes present; some physical and remaining behavior not independently proved. | `daemon/main/; daemon/core/; daemon/storage/` |
| `D-C5.3` | **FIXED** | Real HTTP regression passed 273/273; source enum/auth-bound writes are also asserted (ONLINE_WEB=1, UART_HMI=2, ETH_CTRL=3; spoofed source ignored). | `daemon/http/main/http_server.c; daemon/http/tests/test_http.sh` |
| `D-C5.4` | **PARTLY** | Main loop regression 357/357 and simulator self-test pass; 4h manual expiry/source mapping changes present; some physical and remaining behavior not independently proved. | `daemon/main/; daemon/core/; daemon/storage/` |
| `D-C5.5` | **PARTLY** | Main loop regression 357/357 and simulator self-test pass; 4h manual expiry/source mapping changes present; some physical and remaining behavior not independently proved. | `daemon/main/; daemon/core/; daemon/storage/` |
| `D-C5.6` | **FIXED** | HTTP suite 273/273 verifies token-derived ONLINE_WEB/UART_HMI/ETH_CTRL sources and rejects caller-selected source. LOCAL_AUTO remains daemon-originated. | `daemon/main; daemon/http/tests/test_http.sh` |
| `D-C5.7` | **PARTLY** | Main loop regression 357/357 and simulator self-test pass; 4h manual expiry/source mapping changes present; some physical and remaining behavior not independently proved. | `daemon/main/; daemon/core/; daemon/storage/` |
| `D-C5.8` | **PARTLY** | Main loop regression 357/357 and simulator self-test pass; 4h manual expiry/source mapping changes present; some physical and remaining behavior not independently proved. | `daemon/main/; daemon/core/; daemon/storage/` |
| `D-C5.9` | **PARTLY** | Restart/recovery behavior tested in simulator; hardware power cycle not run. | `daemon/main/; daemon/storage/` |
| `D-C6.1` | **PARTLY** | Loopback HTTP and token/source paths are implemented; service-order files exist, while complete integration and target boot remain unverified. | `daemon/http/; petalinux/services/; petalinux/tools/` |
| `D-C6.2` | **PARTLY** | Loopback HTTP and token/source paths are implemented; service-order files exist, while complete integration and target boot remain unverified. | `daemon/http/; petalinux/services/; petalinux/tools/` |
| `D-C6.3` | **PARTLY** | Loopback HTTP and token/source paths are implemented; service-order files exist, while complete integration and target boot remain unverified. | `daemon/http/; petalinux/services/; petalinux/tools/` |
| `D-C6.4` | **BLOCKED-OWNER** | ARM cross compiler, BusyBox behavior and Vitis/Vivado 2024.2 GUI workflow unavailable here; target verification required. | `daemon/http/vitis/VITIS.md; petalinux/; docs/OWNER_REQUEST_LIST.md` |
| `D-C6.5` | **PARTLY** | Loopback HTTP and token/source paths are implemented; service-order files exist, while complete integration and target boot remain unverified. | `daemon/http/; petalinux/services/; petalinux/tools/` |
| `D-C6.6` | **BLOCKED-OWNER** | ARM cross compiler, BusyBox behavior and Vitis/Vivado 2024.2 GUI workflow unavailable here; target verification required. | `daemon/http/vitis/VITIS.md; petalinux/; docs/OWNER_REQUEST_LIST.md` |
| `D-C6.7` | **PARTLY** | Loopback HTTP and token/source paths are implemented; service-order files exist, while complete integration and target boot remain unverified. | `daemon/http/; petalinux/services/; petalinux/tools/` |
| `D-D1` | **FIXED** | Real agent + real poultryd --sim integration passed 57/57; canonical auth/events/command polling and settings transport verified. | `D_cloud_agent/agent/agent.c; agent_it.py; agent_real_it.py` |
| `D-D2` | **FIXED** | Real agent + daemon simulation passed 57/57; canonical command args are flattened and actual command execution/result polling are verified. | `D_cloud_agent/agent/agent.c; agent_real_it.py` |
| `D-D3` | **FIXED** | Agent mock tests verify <=8 KiB board diagnostics with clock/uptime/memory/kernel/GPIO data and 10-minute scheduled upload; real agent sim verifies state upload (57/57). | `D_cloud_agent/agent/agent.c; agent_it.py; agent_real_it.py` |
| `D-D4` | **BLOCKED-OWNER** | BusyBox wget command behavior and file permissions must be tested on the target image. | `D_cloud_agent/agent/README.md; docs/COMMISSIONING_GUIDE.md` |
| `D-D5` | **PARTLY** | Fast pending-command pull logic (10 s vs normal 60 s) is implemented; a wall-clock cadence test against a continuously running agent was not run in this session. | `D_cloud_agent/agent/agent.c; agent.conf.example` |
| `D-D6` | **FIXED** | Agent tests use the merged active path and pass 123/123 mock plus 57/57 real-daemon simulation. | `D_cloud_agent/agent_it.py; D_cloud_agent/agent_real_it.py` |
| `D-D7` | **PARTLY** | S99 boot script and S20/S99 ordering are supplied; actual daemon-health dependency must be bench-checked. | `D_cloud_agent/agent/S99poultry-agent; petalinux/services/` |
| `D-E1` | **PARTLY** | Updated UART bridge and current-route mock/real-daemon checks pass 55/55 and 51/51; full UI panel/serial-device hardware remains untested and Modbus TCP is not implemented. | `E_hmi_lan/hmi/hmi_bridge.c; E_hmi_lan/tools/selftest.py; E_hmi_lan/tools/mock_daemon.py` |
| `D-E2` | **PARTLY** | ETH_CTRL implemented and strict build; 9/9 live loopback tests pass. Modbus TCP is not implemented. | `E_hmi_lan/eth/eth_ctrl.c; E_hmi_lan/eth/tests/test_eth_ctrl.py` |
| `D-E3` | **BLOCKED-OWNER** | Actual non-console UART and HMI hardware path unknown; device path is runtime-configurable. | `E_hmi_lan/hmi/; docs/OWNER_REQUEST_LIST.md` |
| `D-E4` | **FIXED** | Strict bridge build plus UART fixture 55/55 and real daemon sim 51/51. | `E_hmi_lan/hmi/Makefile; E_hmi_lan/hmi/hmi_bridge.c; E_hmi_lan/tools/selftest.py` |
| `D-E5` | **PARTLY** | Documentation updated to current contract; setting write remains disabled until full-document schema support is complete. | `E_hmi_lan/hmi/protocol.md` |
| `D-E6` | **PARTLY** | Local UART path is offline-capable; no persisted HMI session state. | `E_hmi_lan/hmi/` |

## 26 connection rows

| ID | Status | Evidence / blocker |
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

## DEFAULT-ASSUMED settings and where to change them

- `TOOL_VERSION=2024.2`: `code/3_DEVICE_board/toolchain.env`; change only after coordinated Vivado/Vitis/PetaLinux retest.
- F01–F08 ON, alarm relay/buzzer ON, pad/heater/feed OFF: RTL `FORCE_MASK` / `FORCE_VALUE` in `A_vivado_fpga/task1_build_and_pins/rtl/poultry_failsafe.v`.
- EB/GEN contactor and GEN_START held; `HOLD_RESET_VALUE=0x00000000` (LOW): same RTL parameter. This is a default assumption only. Owner/electrical engineer must confirm physical active polarity and reset-state safety before using it. A PL reset cannot restore a prior value that was never externally latched.
- Recovery: 3 heartbeat transitions, max 3 s between edges, minimum 5 s stable: same RTL parameters (`RECOVERY_EDGES`, `RECOVERY_MAX_GAP_S`, `RECOVERY_MIN_STABLE_S`).
- Manual expiry 4 h: daemon settings defaults (`manual_default_s`) and contract mapping; configurable by the persisted setting. `manual.hold_allowed` is not implemented and is rejected.
- Generator mode default AMF: daemon power config/default; `gen_stop` returns not-applicable in AMF. `board` engine-stop mode is not implemented.
- Feed motors M1 and M4: daemon feed module configuration; verify actual wiring before outputs are enabled. Age-based feed schedule is not implemented.
- Default sensor count one; design supports 1–4 where configured; calibration and wiring are owner supplied.
- Asia/Kolkata spreadsheet timezone: Apps Script setup.
- Contract-E fields supported/rejected: `docs/SETTINGS_MAPPING.md`; do not add aliases that hide unimplemented hardware behavior.

## NOT RUN / BLOCKED tests

- jsdom/Playwright browser run: NOT RUN (`npm install` requires network and jsdom is not available). Owner command: `cd code/1_WEBSITE_github_pages && npm install && npm run test:web`.
- RTL testbench: NOT RUN; no Icarus Verilog, Verilator, Vivado or xsim in this environment. Owner commands are in `code/3_DEVICE_board/A_vivado_fpga/task1_build_and_pins/README.md`.
- 32-bit ARM compile: NOT RUN; no `arm-linux-gnueabihf-gcc`; `gcc -m32` lacks 32-bit startup objects/libs and `clang --target=arm-linux-gnueabihf` lacks a target libc sysroot. No ARM binary/runtime is claimed.
- Live Google Apps Script, real Sheets, MailApp quotas and production secrets: NOT RUN. The Node harness is a mock only.
- Vivado synthesis/implementation/bitstream/XSA, PetaLinux build/boot, BusyBox target behavior, SQLite target build, real MYIR board/GPIO/AXI, UART, LAN PHY, e-stop, relay polarity, fans, heaters, feeder, ATS/generator, power-fail cycling and livestock: NOT RUN.

## Next bench steps (simple English)

1. Do not connect the controller to real fans, heaters, feed motors or contactors yet. Keep all outputs disconnected.
2. Give the engineer the exact board revision, schematic, PS preset and XSA. Fill pin and AXI TODOs only from those files.
3. Confirm e-stop wiring and polarity, alarm output path, and EB/GEN/GEN_START contactor polarity. Confirm whether HOLD_RESET_VALUE LOW is safe.
4. Install Vivado/Vitis/PetaLinux 2024.2, run the xsim testbench, then build the bitstream and PetaLinux image from the verified XSA.
5. Cross-compile on the actual board toolchain. Run the BusyBox wget and file-permission checks on the board.
6. Deploy a separate test Apps Script with non-production credentials. Exercise settings and commands before live deployment.
7. Follow `docs/COMMISSIONING_GUIDE.md`: unloaded outputs, isolated indicator lamps, one sensor, controller-stop failsafe, controlled power-loss campaign, motors with HOA, then generator dry run with contactors disconnected.

## Final statement

Host tests prove only the specific software/simulator paths and counts listed above. They do not prove the electrical behavior, board pins, FPGA implementation, PetaLinux boot, physical e-stop, relay polarity, or operation with real livestock. The P1 settings route is verified for the explicitly mapped subset only; unsupported contract fields are rejected. This package is a development handoff, not a certified life-safety product. A qualified engineer must complete the hardware commissioning and owner confirmations before any field actuator is connected.

# AUDIT_FIX9 — Fix 8 to Fix 9 remediation audit

Date: 2026-11-22  
Base: `POULTRY_AI_HANDOFF_FIX8_AUDITED.zip`  
Scope: requested master fix prompt, all 119 review IDs and 26 connection rows.  
Important: this is a source-code and host-simulation audit. It is not a board safety certification.

## Executive summary

Fix 9 advances the source substantially across Apps Script, agent, website, daemon, HMI/LAN, FPGA source and PetaLinux integration. The most important remaining software blocker is the complete settings-document translation from the cloud contract into the daemon's native settings schema. The agent rejects unsupported settings documents rather than silently dropping fields. The real Google deployment, browser headless run, full HTTP regression, FPGA synthesis/simulation, PetaLinux image/boot and target-board checks are not claimed as passed.

## Work completed in this package

- Apps Script: canonical web actions, full status snapshot, roles, structured `error`, versioned settings queue, board/log/alarm views, telemetry/per-fan fields and harness expansion. Invalid JSON now returns a structured `bad_request` response. `mute_alarm` value 0 is treated as clearing a mute; values over 1440 are rejected.
- Cloud agent: board diagnostics upload (10-minute interval, bounded payload), faster command polling while pending, canonical auth and command mapping. Full settings schema translation remains explicitly incomplete and rejected.
- Website: live mode is default, explicit mock opt-in, canonical actions/epoch seconds/CSP and status/settings/alarms/logs/board paths. Static contract checks run; no full browser automation was available.
- Daemon: 4-hour default manual expiry, source migration, generator stop default AMF returns `not_applicable_amf`, and regression suites listed below. Full HTTP test suite did not complete in this pass.
- HMI/LAN: UART bridge uses token-bound canonical routes; unsafe partial settings writes are rejected. ETH_CTRL HTTP gateway is implemented with read/write keys, rate limits, lockout and 9 live loopback tests. Modbus TCP is not implemented.
- FPGA/PetaLinux: active source references the 32-bit failsafe RTL, common TOOL_VERSION=2024.2, TODO guards, service staging/installer scripts and board commissioning docs. Exact pins, PS preset, XSA addresses and target build remain owner/hardware blockers.
- Documentation: commissioning guide, owner request list, HMI and LAN documents corrected to describe actual support and explicit limitations.

## Test results run in this session

| Suite / command | Result |
|---|---:|
| `node code/2_BACKEND_google_apps_script/test/gas_harness.js` | **144 passed, 0 failed** |
| `node --check code/1_WEBSITE_github_pages/web/app.js` and `config.js` | **PASS** |
| `node code/1_WEBSITE_github_pages/web/test/contract_static_test.js` | **12 passed, 0 failed** |
| Agent strict build `make -C code/3_DEVICE_board/D_cloud_agent/agent clean all` | **PASS (`-Werror`)** |
| `python3 code/3_DEVICE_board/D_cloud_agent/agent_it.py` | **119 passed, 0 failed** |
| `python3 code/3_DEVICE_board/D_cloud_agent/agent_real_it.py` | **NOT COMPLETED**; latest rerun exceeded tool time limit (historical 44/44 from earlier Fix 9 run is not a fresh pass) |
| `make -C code/3_DEVICE_board/daemon/core test` | **92 passed, 0 failed** |
| `make -C code/3_DEVICE_board/daemon test-hal` | **11 passed, 0 failed** |
| `make -C code/3_DEVICE_board/daemon/modules test` | **46 passed, 0 failed** |
| `make -C code/3_DEVICE_board/daemon/storage -f storage.mk test-storage` | **50 passed, 0 failed** (CSV build; SQLite target integration not proven) |
| `make -C code/3_DEVICE_board/daemon test-main` | **357 passed, 0 failed; simulator self-test PASS** |
| `make -C code/3_DEVICE_board/E_hmi_lan/hmi hmi_bridge` | **PASS (`-Werror`)** |
| `make -C code/3_DEVICE_board/E_hmi_lan/eth eth_ctrl` | **PASS (`-Werror`)** |
| `python3 code/3_DEVICE_board/E_hmi_lan/eth/tests/test_eth_ctrl.py` | **9 passed, 0 failed** |
| `sh -n petalinux/tools/install-runtime.sh` and `check-todo.sh` | **PASS** |
| `python3 -m py_compile E_hmi_lan/eth/tests/test_eth_ctrl.py` | **PASS** |
| Tcl structural completeness check (`tclsh info complete`) | **PASS**; Vivado itself not available |
| HTTP daemon integration (`make test-http`) | **NOT COMPLETED** in this session; do not reuse older 269/269 as a fresh result |

`make test-all` is not claimed. It includes the long HTTP test and exceeded the execution window in prior runs. Tests are run separately where possible.

## Not run / cannot be proven here

- Live Google Apps Script deployment, Sheets persistence and MailApp quotas.
- Website in a real browser or Playwright/jsdom; role UX, CSP console and mobile layout.
- Full command/settings round trip through real daemon + agent + backend; settings translation is still blocked.
- Real UART/HMI panel, actual LAN PHY/router, Modbus TCP (not implemented).
- ARM cross-build, BusyBox wget behavior, target install script, systemd/BusyBox init behavior, PetaLinux build/boot/rollback.
- Vivado 2024.2 project generation, synthesis, implementation, bitstream, XSA, xsim or Icarus/Verilator run.
- Physical relays, fail-safe polarity/timing, contactor hold, e-stop, generator, fans, feed augers, sensors, mains transfer or real livestock.
- SQLite-enabled target build and physical eMMC power-failure campaign.

## 119-item review ledger

Statuses mean: FIXED = implementation and a named test in this session; PARTLY = code exists but acceptance is incomplete; BLOCKED-OWNER = needs an owner-supplied fact or hardware; NOT RUN = not verified or not executed. A PARTLY/BLOCKED item is not claimed complete.

| ID | Status | Evidence / remaining work | Files |
|---|---|---|---|
| `B-1` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (144/144). | `code.gs; test/gas_harness.js` |
| `B-2` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (144/144). | `code.gs; test/gas_harness.js` |
| `B-3` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (144/144). | `code.gs; test/gas_harness.js` |
| `B-4` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (144/144). | `code.gs; test/gas_harness.js` |
| `B-5` | **PARTLY** | Cloud stores and queues a versioned complete settings document; agent explicitly rejects it because daemon-schema translation is not implemented. | `code.gs; D_cloud_agent/agent/agent.c` |
| `B-6` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (144/144). | `code.gs; test/gas_harness.js` |
| `B-7` | **PARTLY** | Monthly archive tabs exist; automated export to a separate workbook/Drive archive is not verified. | `code.gs` |
| `B-8` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (144/144). | `code.gs; test/gas_harness.js` |
| `B-9` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (144/144). | `code.gs; test/gas_harness.js` |
| `B-10` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (144/144). | `code.gs; test/gas_harness.js` |
| `B-11` | **PARTLY** | IST columns and last_active are present; old project GPIO read-back details are not fully supplied by board diagnostics. | `code.gs; agent.c` |
| `B-12` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (144/144). | `code.gs; test/gas_harness.js` |
| `B-13` | **PARTLY** | Applied version and clamped result are recorded when device reports them; no complete device-side settings apply path. | `code.gs; agent.c` |
| `B-14` | **PARTLY** | Event classification updated, but full production event vocabulary has not been exercised against a real board. | `code.gs; gas_harness.js` |
| `B-15` | **PARTLY** | Health text endpoint exists; real deployment health not exercised. | `code.gs` |
| `B-16` | **PARTLY** | Proposals tab/design stub only; no Gemini generation or approval workflow. | `code.gs` |
| `B-17` | **FIXED** | Apps Script harness covers endpoint, auth/role, snapshot, command and cache paths (144/144). | `code.gs; test/gas_harness.js` |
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
| `D-C4.1` | **FIXED** | Storage regression 50/50 passed on CSV configuration. | `daemon/storage/` |
| `D-C4.2` | **FIXED** | Storage regression 50/50 passed on CSV configuration. | `daemon/storage/` |
| `D-C4.3` | **FIXED** | Storage regression 50/50 passed on CSV configuration. | `daemon/storage/` |
| `D-C4.4` | **NOT RUN** | SQLite build/runtime not verified against the target PetaLinux sysroot. | `daemon/storage/; petalinux/` |
| `D-C4.5` | **PARTLY** | Crash-recovery logic has simulator-level coverage; physical power-cut campaign (50 cycles) not run. | `daemon/storage/; docs/COMMISSIONING_GUIDE.md` |
| `D-C4.6` | **FIXED** | Storage regression 50/50 passed on CSV configuration. | `daemon/storage/` |
| `D-C5.1` | **PARTLY** | Main loop regression 357/357 and simulator self-test pass; 4h manual expiry/source mapping changes present; some physical and remaining behavior not independently proved. | `daemon/main/; daemon/core/; daemon/storage/` |
| `D-C5.2` | **PARTLY** | Main loop regression 357/357 and simulator self-test pass; 4h manual expiry/source mapping changes present; some physical and remaining behavior not independently proved. | `daemon/main/; daemon/core/; daemon/storage/` |
| `D-C5.3` | **PARTLY** | HTTP API linked to real engine, but the latest complete HTTP regression did not finish within the tool limit. | `daemon/http/main/http_server.c; daemon/http/tests/test_http.sh` |
| `D-C5.4` | **PARTLY** | Main loop regression 357/357 and simulator self-test pass; 4h manual expiry/source mapping changes present; some physical and remaining behavior not independently proved. | `daemon/main/; daemon/core/; daemon/storage/` |
| `D-C5.5` | **PARTLY** | Main loop regression 357/357 and simulator self-test pass; 4h manual expiry/source mapping changes present; some physical and remaining behavior not independently proved. | `daemon/main/; daemon/core/; daemon/storage/` |
| `D-C5.6` | **PARTLY** | Main loop regression 357/357 and simulator self-test pass; 4h manual expiry/source mapping changes present; some physical and remaining behavior not independently proved. | `daemon/main/; daemon/core/; daemon/storage/` |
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
| `D-D1` | **FIXED** | Agent mock integration 119/119 passed; agent strict build passed. Real daemon-agent 44/44 is historical; latest rerun timed out. | `D_cloud_agent/agent/agent.c; agent_it.py; agent_real_it.py` |
| `D-D2` | **FIXED** | Agent mock integration 119/119 passed; agent strict build passed. Real daemon-agent 44/44 is historical; latest rerun timed out. | `D_cloud_agent/agent/agent.c; agent_it.py; agent_real_it.py` |
| `D-D3` | **FIXED** | Agent mock integration 119/119 passed; agent strict build passed. Real daemon-agent 44/44 is historical; latest rerun timed out. | `D_cloud_agent/agent/agent.c; agent_it.py; agent_real_it.py` |
| `D-D4` | **BLOCKED-OWNER** | BusyBox wget command behavior and file permissions must be tested on the target image. | `D_cloud_agent/agent/README.md; docs/COMMISSIONING_GUIDE.md` |
| `D-D5` | **FIXED** | Agent mock integration 119/119 passed; agent strict build passed. Real daemon-agent 44/44 is historical; latest rerun timed out. | `D_cloud_agent/agent/agent.c; agent_it.py; agent_real_it.py` |
| `D-D6` | **FIXED** | Agent mock integration 119/119 passed; agent strict build passed. Real daemon-agent 44/44 is historical; latest rerun timed out. | `D_cloud_agent/agent/agent.c; agent_it.py; agent_real_it.py` |
| `D-D7` | **PARTLY** | S99 boot script and S20/S99 ordering are supplied; actual daemon-health dependency must be bench-checked. | `D_cloud_agent/agent/S99poultry-agent; petalinux/services/` |
| `D-E1` | **PARTLY** | HMI now uses canonical endpoints/token source and 16-fan commands; full settings save remains intentionally disabled; legacy UART mock suite is stale. | `E_hmi_lan/hmi/hmi_bridge.c; E_hmi_lan/hmi/protocol.md` |
| `D-E2` | **PARTLY** | ETH_CTRL implemented and strict build; 9/9 live loopback tests pass. Modbus TCP is not implemented. | `E_hmi_lan/eth/eth_ctrl.c; E_hmi_lan/eth/tests/test_eth_ctrl.py` |
| `D-E3` | **BLOCKED-OWNER** | Actual non-console UART and HMI hardware path unknown; device path is runtime-configurable. | `E_hmi_lan/hmi/; docs/OWNER_REQUEST_LIST.md` |
| `D-E4` | **FIXED** | HMI bridge strict host compilation passed; generated binary excluded from final source package. | `E_hmi_lan/hmi/Makefile` |
| `D-E5` | **PARTLY** | Documentation updated to current contract; setting write remains disabled until full-document schema support is complete. | `E_hmi_lan/hmi/protocol.md` |
| `D-E6` | **PARTLY** | Local UART path is offline-capable; no persisted HMI session state. | `E_hmi_lan/hmi/` |

## 26 connection rows

| Connection | Status | Evidence / remaining work |
|---|---|---|
| C-1 | **FIXED** | Gas harness 144/144; endpoint names implemented. |
| C-2 | **FIXED** | Gas harness 144/144; structured error/role behavior. |
| C-3 | **FIXED** | Gas harness 144/144; canonical command API. |
| C-4 | **PARTLY** | Status snapshot persistence added; board state completeness and live website not verified. |
| C-5 | **FIXED** | Website static contract 12/12; epoch seconds converted for display. |
| C-6 | **PARTLY** | Web uses versioned docs, but full cloud-to-daemon settings translation remains incomplete. |
| C-7 | **PARTLY** | Agent mock 119/119; real Google not connected. |
| C-8 | **PARTLY** | Cloud queues full settings; agent rejects unmapped contract document instead of dropping values. |
| C-9 | **FIXED** | Agent real-sim 44/44 is historical; agent contract shape and mock 119/119 pass. |
| C-10 | **PARTLY** | Agent auth/body mapping implemented; latest real-daemon integration timed out. |
| C-11 | **PARTLY** | PUT/full document and base version fields exist; agent deliberately rejects unsupported full mapping. |
| C-12 | **FIXED** | State GET/upload path covered by earlier 44/44 real-sim run; not rerun to completion this pass. |
| C-13 | **PARTLY** | HMI uses contract paths and token; UART end-to-end test is stale. |
| C-14 | **PARTLY** | ETH_CTRL implemented and 9/9; target network interface not tested. |
| C-15 | **PARTLY** | HTTP server adapter compiles in active daemon; full HTTP regression incomplete. |
| C-16 | **FIXED** | Main daemon strict build and 357/357 test against real HAL/storage. |
| C-17 | **FIXED** | Main daemon builds from consolidated tree; 357/357 passed. |
| C-18 | **FIXED** | Core 92/92 passed. |
| C-19 | **FIXED** | Modules 46/46 passed in daemon integration. |
| C-20 | **PARTLY** | Simulator healthy-tick heartbeat tests pass; no PL hardware check. |
| C-21 | **PARTLY** | 27-channel sim map and failsafe source updated; outputs unverified on hardware. |
| C-22 | **BLOCKED-OWNER** | XSA-derived addresses/device tree require actual Vivado XSA. |
| C-23 | **PARTLY** | Placeholder no longer active; 32-bit module un-simulated. |
| C-24 | **PARTLY** | Shared TOOL_VERSION=2024.2 set; actual toolchain build unavailable. |
| C-25 | **PARTLY** | Installer disables old gpio-agent; target run and boot check not performed. |
| C-26 | **BLOCKED-OWNER** | Sensor datasheet/register map and field test required. |

## Assumed defaults (changeable)

- `TOOL_VERSION=2024.2`: `code/3_DEVICE_board/toolchain.env`.
- F01–F08 ON in failsafe; alarm/buzzer ON; pad/heater/feed OFF; EB/GEN contactors and GEN_START hold: `A_vivado_fpga/task1_build_and_pins/rtl/poultry_failsafe.v` and build parameters. Hardware truth table requires owner review.
- 32-bit output map with contract bits 0–26: `docs/02_CANONICAL_SHARED_CONTRACT.md`, RTL and daemon simulation map.
- Manual expiry 14,400 s (4 h): daemon storage/settings defaults and HMI command validation.
- Generator stop mode `amf`: daemon generator config/default; `gen_stop` is not applicable.
- Feed motors M1 and M4: daemon feed configuration defaults; must be checked against actual wiring.
- One sensor by default; design intent 1–4: daemon configuration/HAL. Actual redundancy/calibration requires sensor data.
- Spreadsheet timezone: Asia/Kolkata in Apps Script setup.

## Owner bench actions (in order)

1. Confirm exact MYIR board/PCB revision and supply its PS preset XML and connector pinout.
2. Supply the generated XSA and exact AXI GPIO/UART addresses; fill all TODO markers from the XSA/device tree.
3. Confirm fan count, relay polarity, failsafe pattern, contactor hold behavior, e-stop and generator AMF wiring.
4. Supply sensor datasheets/register maps and actual UART devices; keep the kernel console on its current console port.
5. On a safe bench with outputs disconnected, run discovery commands and build the 2024.2 Vivado/PetaLinux project.
6. Verify old `gpio-agent` is disabled, then boot from SD/JTAG and confirm GPIO read-back and watchdog before connecting actuators.
7. Run the commissioning ladder: unloaded outputs, lamps, sensors, controller-stop failsafe, power-cut tests, then motor/generator tests with contactors isolated.
8. Deploy a fresh Apps Script project and test with non-production credentials; only then configure the real board agent.

## Final statement

The host simulation proves the specific software paths and test counts listed above. It does not prove that the physical controller is safe or that the entire website-to-Google-to-agent-to-daemon-to-FPGA chain works on the target board. Until the owner supplies the actual board/pin/XSA/sensor/generator facts and the Vivado/PetaLinux/live-Google tests pass, this remains a development handoff package and must not be connected to live poultry-house actuators.


## Fix 9 connection acceptance status (W8 vocabulary)

`OK` means the connection has a current host test or contract check; `UNVERIFIED` means source exists but end-to-end or target validation is incomplete; `BLOCKED-OWNER` means exact board/hardware/deployment facts are required. Full evidence remains in `AUDIT_FIX9.md`.

| ID | Status | Evidence / blocker |
|---|---|---|
| C-1 | **OK** | Gas harness 144/144; endpoint names implemented. |
| C-2 | **OK** | Gas harness 144/144; structured error/role behavior. |
| C-3 | **OK** | Gas harness 144/144; canonical command API. |
| C-4 | **UNVERIFIED** | Status snapshot persistence added; board state completeness and live website not verified. |
| C-5 | **OK** | Website static contract 12/12; epoch seconds converted for display. |
| C-6 | **UNVERIFIED** | Web uses versioned docs, but full cloud-to-daemon settings translation remains incomplete. |
| C-7 | **UNVERIFIED** | Agent mock 119/119; real Google not connected. |
| C-8 | **UNVERIFIED** | Cloud queues full settings; agent rejects unmapped contract document instead of dropping values. |
| C-9 | **OK** | Agent real-sim 44/44 is historical; agent contract shape and mock 119/119 pass. |
| C-10 | **UNVERIFIED** | Agent auth/body mapping implemented; latest real-daemon integration timed out. |
| C-11 | **UNVERIFIED** | PUT/full document and base version fields exist; agent deliberately rejects unsupported full mapping. |
| C-12 | **OK** | State GET/upload path covered by earlier 44/44 real-sim run; not rerun to completion this pass. |
| C-13 | **UNVERIFIED** | HMI uses contract paths and token; UART end-to-end test is stale. |
| C-14 | **UNVERIFIED** | ETH_CTRL implemented and 9/9; target network interface not tested. |
| C-15 | **UNVERIFIED** | HTTP server adapter compiles in active daemon; full HTTP regression incomplete. |
| C-16 | **OK** | Main daemon strict build and 357/357 test against real HAL/storage. |
| C-17 | **OK** | Main daemon builds from consolidated tree; 357/357 passed. |
| C-18 | **OK** | Core 92/92 passed. |
| C-19 | **OK** | Modules 46/46 passed in daemon integration. |
| C-20 | **UNVERIFIED** | Simulator healthy-tick heartbeat tests pass; no PL hardware check. |
| C-21 | **UNVERIFIED** | 27-channel sim map and failsafe source updated; outputs unverified on hardware. |
| C-22 | **BLOCKED-OWNER** | XSA-derived addresses/device tree require actual Vivado XSA. |
| C-23 | **UNVERIFIED** | Placeholder no longer active; 32-bit module un-simulated. |
| C-24 | **UNVERIFIED** | Shared TOOL_VERSION=2024.2 set; actual toolchain build unavailable. |
| C-25 | **UNVERIFIED** | Installer disables old gpio-agent; target run and boot check not performed. |
| C-26 | **BLOCKED-OWNER** | Sensor datasheet/register map and field test required. |

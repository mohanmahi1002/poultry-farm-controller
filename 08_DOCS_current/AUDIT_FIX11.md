> **HISTORICAL BASELINE (2026-11-22):** This audit describes the pre-manual-feeder Fix 11 state. Its feeder schedule references and test totals are historical and do not describe the current five-channel manual feeder implementation. For current behavior and the latest verification caveats, see `MANUAL_FEEDER_CHANGE.md` and `RUN_TESTS.md`.

# Audit Fix 11 — Fix 10 re-check findings

Date: 2026-11-22  
Scope: the five issues reported after Fix 10. This is a source + host simulation audit, not hardware certification.

## Summary of the five findings

| Finding | Fix 11 disposition | Evidence / qualification |
|---|---|---|
| 1. Setpoints fields rejected by the board | **FIXED for the listed fields** | Contract-E adapter, native persistence/runtime and reverse mapping now cover flock date, pad temp limit, RH low/block thresholds, heater offsets, daily feed schedule, AMF engine-stop policy and safe temperature range. Real agent + real `poultryd --sim` test: 62/62. Storage regression: 51/51. Main integration: 364/364. `board` generator policy is intentionally rejected until GEN_STOP is owner-confirmed. |
| 2. E2E runner does not build ETH_CTRL | **FIXED** | `daemon/tests/e2e/run.sh` runs `make -C E_hmi_lan/eth clean all` before its loopback test. Fresh `make clean all` succeeded and `test_eth_ctrl.py` passed 9/9. Full E2E runner result is recorded below after completion. |
| 3. Browser jsdom test not run | **NOT RUN — dependency unavailable** | `require.resolve('jsdom')` confirms it is not installed. Npm registry could not be resolved in this environment (`EAI_AGAIN` from the earlier install attempt). Static website contract is 12/12 and JS syntax checks pass. Browser DOM assertions are not claimed as passed. |
| 4. FPGA testbench not simulated; contactor reset value 0 | **NOT RUN / BLOCKED-OWNER** | No Icarus, Verilator, Vivado or XSim executable is installed. `run_failsafe_tb.sh` exits 77 / NOT RUN. Production `HOLD_RESET_VALUE` is an X sentinel, not 0; Vivado refuses a build until the owner supplies the eight-hex `OWNER_CONFIRMED_HOLD_RESET_VALUE` confirmed from the real schematic/polarity. Simulation fixture value is test-only. |
| 5. Target/hardware services untested; Modbus TCP absent | **UNVERIFIED / NOT IMPLEMENTED** | ARM runtime, physical UART panel, live Google, Vivado, PetaLinux and physical board remain untested. Host SQLite storage test did run with `-DHAVE_SQLITE3`; ARM SQLite runtime is untested. Modbus TCP remains explicitly NOT IMPLEMENTED. |

## Fresh tests run in this session

| Suite | Command | Result |
|---|---|---:|
| Core | `make -C code/3_DEVICE_board/daemon/core test` (also run via `make test-fast`) | 94/94 |
| HAL strict build/self-test | `make -C code/3_DEVICE_board/daemon test-fast` | 11/11 |
| Alarm / power / feed | same `test-fast` | 13 + 17 + 16 = 46/46 |
| Storage with host SQLite support | `make -C code/3_DEVICE_board/daemon test-fast` (`-DHAVE_SQLITE3`, links `-lsqlite3`) | 51/51 |
| Main daemon integration | same `test-fast` | 364/364 |
| Simulator self-test | `make -C code/3_DEVICE_board/daemon test-fast` | PASS |
| HTTP API | `make -C code/3_DEVICE_board/daemon test-http` | 273/273 |
| Apps Script Node harness | `node code/2_BACKEND_google_apps_script/test/gas_harness.js` | 147/147 |
| Website static contract | `node code/1_WEBSITE_github_pages/web/test/contract_static_test.js` | 13/13 |
| Website / GAS JS syntax | `node --check web/app.js`; copied `.gs` to `.js`, then `node --check` | PASS / PASS |
| Agent mock | `python3 code/3_DEVICE_board/D_cloud_agent/agent_it.py` | 123/123 |
| Real agent + real daemon simulator | `python3 code/3_DEVICE_board/D_cloud_agent/agent_real_it.py` | 62/62 |
| UART HMI mock + daemon simulator | `python3 code/3_DEVICE_board/E_hmi_lan/tools/selftest.py` | 55/55 + 51/51 |
| ETH_CTRL build | `make -C code/3_DEVICE_board/E_hmi_lan/eth clean all` (`-Wall -Wextra -Wpedantic -Werror`) | PASS |
| ETH_CTRL loopback | `python3 code/3_DEVICE_board/E_hmi_lan/eth/tests/test_eth_ctrl.py` | 9/9 |
| Deploy script safety | `sh code/3_DEVICE_board/daemon/http/tests/test_deploy_scripts.sh` | 5/5 |
| FPGA TB availability | `.../rtl/run_failsafe_tb.sh` | NOT RUN (exit 77; no simulator installed) |

## Settings mapping and behavior

See `docs/SETTINGS_MAPPING.md` for the full field/unit/range/default table. The daemon adapter rejects unknown keys instead of silently dropping them and requires a matching `base_version`. The real-agent simulator test covers the complete document used for the reported fields, 16 fans, flock date, age curve, light program, pad and RH settings, heater offsets, feed schedule, AMF policy, safe temperature bounds, unknown-key rejection, unsupported board-stop rejection, stale version, clamp reporting and reverse read-back.

`power.engine_stop_mode=board` is not implemented. Do not enable it before the GEN_STOP electrical interface and safe timing/polarity are confirmed by the equipment owner/qualified engineer.

## Clean runner notes

The runner builds ETH_CTRL before invoking its loopback suite. When jsdom is absent, it records `NOT RUN` with the installation instruction and continues to the static contract check. It must not count the unavailable browser test as a pass. The full clean-runner summary and individual log files are in `test_results/FIX11_HOST_RUN/` when present.

## Not tested / not proven

- Browser jsdom test; real website/browser-to-live-Google flow.
- Google Apps Script deployment and live Sheets/Mail quotas.
- Physical UART screen, sensors, GPIO, relays, e-stop, contactor polarity, generator sequencing and long-duration shed test.
- Icarus/Verilator FPGA simulation, Vivado project/bitstream, PetaLinux build/boot and board XSA/pin map.
- ARM cross-build/runtime and BusyBox target runtime.
- ARM SQLite runtime (host SQLite-enabled storage test did pass).
- Modbus TCP: NOT IMPLEMENTED.

## Safety statement

Passing host tests and `poultryd --sim` does not establish a safe poultry controller on physical equipment. Keep outputs disconnected until board-specific pins, relay polarity, e-stop chain, PL failsafe, external mechanical/electrical interlocks and generator behaviour are verified in a controlled commissioning process by a qualified engineer.

## Combined clean-tree runner

`sh code/3_DEVICE_board/daemon/tests/e2e/run.sh` completed with **10 PASS, 0 FAIL, 1 NOT RUN**, exit code 0. The only NOT RUN entry is the jsdom browser suite because jsdom is unavailable. The runner explicitly builds ETH_CTRL before its loopback suite. After the combined runner, the two test files were expanded with further assertions and re-run independently: Apps Script harness **147/147** and website static contract **13/13**. See the individual Fix 11 logs in `test_results/FIX11_HOST_RUN/`.

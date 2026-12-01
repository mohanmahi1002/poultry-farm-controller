> Historical Fix 11 handoff. Some original statements below describe the former automatic feeder schedule. The current behavior is superseded by `MANUAL_FEEDER_CHANGE.md`: five independent manual feeder outputs, no feeder sensor inputs or automatic schedule.

# Poultry Shed Controller — Fix 11 handoff

This ZIP contains the updated source and host-test evidence for Fix 11. It is **not hardware-certified** and must not be connected to live poultry-house actuators.

## Start here

1. Read `AUDIT_FIX11.md` for the five Fix 10 re-check findings, exact tests, and remaining limits.
2. Read `docs/SETTINGS_MAPPING.md` for the Contract-E to native settings map and deliberate generator stop restriction.
3. Read `docs/OWNER_REQUEST_LIST.md` and `docs/COMMISSIONING_GUIDE.md` before any board work.
4. Read `docs/02_CANONICAL_SHARED_CONTRACT.md` before changing an interface.
5. Do not energise outputs until a qualified engineer has confirmed the board pin map, e-stop chain, contactor polarity, failsafe operation and independent interlocks.

## Fix 11 host verification

- Daemon fast suites: core **94/94**; HAL **11/11**; alarms/power/feed **46/46**; storage **51/51**; main integration **364/364**; simulator self-test PASS.
- HTTP API: **273/273**.
- Contract-E settings round trip through real agent + real `poultryd --sim`: **62/62**.
- Apps Script Node harness: **147/147** (mock only, not live Google).
- Website static contract: **13/13**; JavaScript syntax checks PASS. Browser jsdom test is **NOT RUN** (jsdom not installed; package registry DNS unavailable in this environment).
- Cloud agent mock: **123/123**.
- UART HMI mock: **55/55**; UART HMI + daemon simulation: **51/51**. Physical UART panel not tested.
- ETH_CTRL clean build + loopback: **9/9**. Modbus TCP is **NOT IMPLEMENTED**.
- Deployment script safety: **5/5**.
- Failsafe RTL testbench: **NOT RUN**; neither Icarus Verilog nor Verilator is installed. Vivado/XSim is also unavailable.

Run available host suites from `code/3_DEVICE_board/daemon/` with `make test-fast` and `make test-http`, or use `tests/e2e/run.sh`. The runner builds ETH_CTRL before its loopback test and labels missing optional tools as NOT RUN.

## Fix 11 settings coverage

The Setpoints fields identified in the Fix 10 re-check now have daemon storage/runtime mappings and regression coverage: `flock_start_date`, `pad.temp_limit_c`, `humidity.rh_low_limit`, `humidity.pad_rh_block`, heater offsets, feed schedule, `power.engine_stop_mode=amf`, and safe temperature bounds. `power.engine_stop_mode=board` remains rejected until GEN_STOP wiring and sequence are physically confirmed. See `docs/SETTINGS_MAPPING.md`.

## Not proven / owner actions

- jsdom browser test and full browser-to-live-Google flow.
- FPGA simulation, Vivado synthesis/bitstream, PetaLinux build/boot, ARM target runtime and BusyBox.
- Physical board, real UART panel, sensors, relay read-back, e-stop, EB/GEN contactors, generator stop and long-run tests.
- SQLite host test does not prove ARM SQLite runtime. Live Google Apps Script deployment was not tested.
- Contactor reset polarity is deliberately unconfigured (`X` sentinel). The Vivado build requires owner-confirmed `OWNER_CONFIRMED_HOLD_RESET_VALUE`; do not guess it.
- Modbus TCP is not implemented.

## Active directories

- `code/1_WEBSITE_github_pages/web/` — website source and checks.
- `code/2_BACKEND_google_apps_script/` — Apps Script and Node harness.
- `code/3_DEVICE_board/daemon/` — active daemon.
- `code/3_DEVICE_board/D_cloud_agent/agent/` — active cloud agent and real-daemon integration test.
- `code/3_DEVICE_board/E_hmi_lan/` — UART bridge and ETH_CTRL.
- `code/3_DEVICE_board/A_vivado_fpga/` and `code/3_DEVICE_board/petalinux/` — hardware sources and owner-guarded build setup.
- `code/3_DEVICE_board/C_daemon/` — historical archive, read-only.

Combined clean-tree runner: **10 PASS, 0 FAIL, 1 NOT RUN** (jsdom browser suite only), exit code 0. See `AUDIT_FIX11.md` and `test_results/FIX11_HOST_RUN/` for the complete log set.

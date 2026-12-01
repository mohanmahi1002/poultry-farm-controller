# Changes in Fix 11 — follow-up to Fix 10 re-check

Date: 2026-11-22

## 1. Website Setpoints -> Apps Script -> agent -> daemon

- Expanded the Contract-E adapter in `code/3_DEVICE_board/daemon/storage/settings.c` and the persisted app settings in `settings.h` to include:
  - `flock_start_date`;
  - `pad.temp_limit_c`;
  - `humidity.rh_low_limit` and `humidity.pad_rh_block`;
  - `heater.on_offset_c` and `heater.off_offset_c`;
  - `feed.schedule[]`;
  - `power.engine_stop_mode=amf`;
  - `limits.safe_min_c` and `limits.safe_max_c`.
- Added strict schema/range validation, unknown nested-key and schedule-row rejection, strict clock parsing, real calendar-date validation, base-version checking, merge semantics and reverse serialization.
- Connected the flock date to age-day computation; schedule execution to the feed controller; pad temperature/RH inhibits to pad control; and safe temperature envelope to sensor validity/fallback behavior.
- Added Contract-E reverse mapping in `code/2_BACKEND_google_apps_script/code.gs` and Setpoints form save/read support in `code/1_WEBSITE_github_pages/web/app.js`.
- `board` engine-stop policy deliberately remains rejected. Only `amf` is enabled until the GEN_STOP hardware wiring, polarity and safe stop sequence are verified. The response now preserves the GEN_STOP reason in the bounded result message.

## 2. Agent integration test and clean runner

- Corrected the active `agent_real_it.py` path calculation: it now builds the agent from its own folder and resolves the active daemon from the board root.
- Kept the historical top-level `D_cloud_agent/agent_real_it.py` path as a compatibility wrapper to the active test.
- The clean E2E runner builds ETH_CTRL (`make clean all`) before the loopback test. The ETH test no longer depends on an old checked-in executable.

## 3. FPGA failsafe safety and test instructions

- Added `rtl/run_failsafe_tb.sh` for Icarus Verilog / Verilator detection and `rtl/run_xsim.sh` for Vivado XSim.
- Added `rtl/FAILSAFE_TESTING.md` with exact commands and the meaning of the test-only `HOLD_RESET_VALUE`.
- Production `HOLD_RESET_VALUE` remains an X sentinel; `vivado/build.tcl` requires `OWNER_CONFIRMED_HOLD_RESET_VALUE` in the board config. No EB/GEN polarity was guessed. This is intentionally blocked until the owner supplies the schematic-confirmed value.

## 4. Documentation

- Updated the current quick-start handoff, settings schema and Fix Progress.
- Added `AUDIT_FIX11.md` with fresh test counts, exact command paths, limitations and owner actions.
- Updated `review/14_CONNECTIONS_MATRIX.md` and `review/15_MISSING_FEATURES.md` with the Fix 11 status delta.

## 5. No destructive project cleanup

Historical code, review files and previous fix reports remain. Generated executables, object/build outputs, Python caches and simulation data are excluded from the final package.

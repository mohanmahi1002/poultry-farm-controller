# Fix 7 — Complete cloud state integration and second audit

**Base:** `POULTRY_AI_HANDOFF_FIXED_COMPLETE.zip` (Fix 6f delivery)
**Scope:** implement the outstanding Fix 6e2 state upload and real sensor telemetry path; audit integration and test reliability; preserve all existing project files and features.

## 1. Fix 6e2 implementation

### Board cloud agent (`code/3_DEVICE_board/D_cloud_agent/agent/agent.c`)
- Every sync performs a best-effort `GET /api/state` after the daemon event response has been consumed.
- The state is enriched with the agent's existing network facts and `board.agent` / `board.device_id` using the already-tested `build_state()` path.
- The complete JSON object is sent in the sync request as `state` (bounded by the existing 20 KiB state limit and 96 KiB request buffer).
- A real telemetry sample is extracted from `sensor.temp`, `sensor.rh`, and `sensor.valid`, timestamped from the daemon state clock (or current system time if the daemon timestamp is invalid).
- The telemetry sample uses its timestamp as its sample ID. The Apps Script side now has an independent sample cursor; it does not share the daemon event sequence cursor.
- If `/api/state` returns an error, invalid JSON, or an oversized document, the agent omits state/sample and still uploads events / health. This preserves event store-and-forward.

### Apps Script (`code/2_BACKEND_google_apps_script/code.gs`)
- Added singleton `device_state` sheet with columns `device_id`, `received`, `board_ts`, `state_json`.
- `setup()` creates this tab. It is deliberately not part of monthly archival because it holds only the latest snapshot.
- `saveDeviceState_()` accepts only a JSON object up to 20 KiB, requires a device ID, and rejects a state whose `board.device_id` conflicts with the request device ID. Invalid snapshots do not overwrite the last good snapshot.
- `hSync_()` persists the snapshot and reports `state_saved` in its response.
- Viewer `status` now returns `device_state` containing the latest parsed snapshot and receive/board timestamps.
- Added `last_sample_id` to the script state and use it for telemetry samples; daemon event `last_id` and `acked_id` remain independent.

## 2. Test and reliability repairs

- `agent_it.py`: mock agent integration now checks enriched state upload, sensor telemetry values, timestamp-ID deduplication, and graceful event upload when `/api/state` returns HTTP 500.
- `agent_real_it.py`: real cloud agent + real `poultryd --sim` integration now checks that the 16-fan state document and sensor telemetry sample reach the mock cloud.
- Both agent integration harnesses allocate free loopback ports instead of fixed ports. The real-agent test now checks for a telemetry sample across all sync requests, because the first sync in a run can contain the sample while the next sync correctly omits it due to the 60-second sample cursor.
- `daemon/http/tests/test_http.sh`: added the previously missing fifth port, allocates five free loopback ports by default, and cleanup now kills direct PIDs as well as their process groups.
- Updated Apps Script / cloud README contract descriptions and top-level handoff status.
- No control logic, GPIO mapping, relay polarity, hardware pins, generator stop semantics, or safety interlocks were changed.

## 3. Verification results

| Suite | Result |
|---|---:|
| Apps Script mock (`gas_harness.js`) | **71 passed, 0 failed** |
| Cloud agent vs mock daemon/cloud (`agent_it.py`) | **117 passed, 0 failed** |
| Cloud agent vs real daemon simulator (`agent_real_it.py`) | **44 passed, 0 failed** |
| Core | **92 passed, 0 failed** |
| HAL | **11 passed, 0 failed** |
| Modules (alarms + power + feed) | **46 passed, 0 failed** |
| Storage (CSV backend) | **44 passed, 0 failed**; SQLite-specific scenarios were skipped because this test build did not enable `HAVE_SQLITE3` |
| Daemon main loop | **357 passed, 0 failed**; `poultryd --sim --selftest` passed |
| Daemon HTTP API integration | **NOT COMPLETE in this audit**: the dynamic-port run exceeded the command time limit during the longer HTTP regression sequence; an earlier fixed-port run had 269 passing checks, but that is not counted as a current full pass |
| UART HMI | **50 passed, 0 failed** |
| LAN HTTP/Modbus | **74 passed, 0 failed** |
| Apps Script JavaScript syntax, C agent `-Werror` build, Python compileall | **PASS** |

The aggregate daemon `make test-all` was attempted but exceeded the 300-second command execution window during the long HTTP API suite. In this second audit, the HTTP suite was started independently with dynamic ports but again exceeded the execution window before completion; it is therefore explicitly NOT marked as passing. The earlier 269/269 fixed-port result is historical evidence only, not a current verification of the final harness. All other listed suites were run independently in this audit.

## 4. Remaining open items — explicitly not claimed complete

1. `gen_stop` remains HTTP 501 until the owner confirms whether the board directly stops the generator or an independent AMF controller owns stop semantics. Do not guess this safety behavior.
2. Fix 6f board upload and Fix 6g fast pull remain in the progress table.
3. Real MYIR board / GPIO / AXI / relay polarity / watchdog / RTC / hardware failsafe tests remain unverified.
4. Vivado synthesis, constraints, timing closure, bitstream, and PetaLinux target build/deployment remain unverified.
5. Live Google Apps Script deployment, Sheets behavior/quotas, triggers, MailApp, and BusyBox wget behavior remain unverified.
6. This is software/simulator verification, not livestock life-safety certification.

## 5. Preservation

No original project file, module, feature, dataset, or historical report was intentionally removed. The Fix 7 report is added alongside the existing history. Generated binaries and Python cache directories are excluded from the handoff archive.


## 6. Second-audit follow-up (2026-11-22)

- Reopened the delivered Fix 6f archive and compared its file list with the working tree: **all 291 files from the base archive are present**; no original file was removed. The working tree has additional Fix 7 files and build/test outputs, which are excluded from the final source handoff archive where appropriate.
- Rebuilt the cloud agent with `-std=c11 -O2 -Wall -Wextra -Wpedantic -Werror`: PASS.
- Re-ran Apps Script syntax validation with `node --check < code.gs`: PASS.
- Re-ran `gas_harness.js`: **71 passed, 0 failed**.
- Re-ran `agent_it.py`: **117 passed, 0 failed**.
- Re-ran `agent_real_it.py`: **44 passed, 0 failed** after correcting the test to search all sync requests for the decimated sample. The application behaviour was correct; the former test incorrectly required the sample to be in the final sync even though it is sent only once per configured telemetry bucket.
- Re-ran daemon core (92), HAL (11), modules (46), storage CSV (44), daemon main loop (357), UART HMI (50), and LAN HTTP/Modbus (74): all passed. SQLite-specific storage tests were skipped because the test build did not enable `HAVE_SQLITE3`.
- The HTTP suite did not finish within the execution window. Do not treat the historical 269/269 run as a pass for the current dynamic-port harness.

### Remaining software and owner/hardware blockers

- `6f` board upload and `6g` fast-pull while a command is pending are still not implemented in this Fix 7 scope. They are separate agent/backend features and remain TODO.
- `gen_stop` remains HTTP 501 pending the owner's generator/AMF stop-semantics decision; this must not be guessed.
- Website/backend end-to-end browser verification, real Google Apps Script deployment, BusyBox wget, FPGA/Vivado synthesis/timing/bitstream, PetaLinux build/deployment, and real board GPIO/relay/sensor/watchdog/failsafe verification remain unverified.
- No hardware safety certification is claimed.

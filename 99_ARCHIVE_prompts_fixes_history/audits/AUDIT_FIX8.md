# Fix 8 — Independent audit of the Fix 7 handoff

**Date:** 2026-11-22  
**Base:** `POULTRY_AI_HANDOFF_FIX7_SECOND_AUDIT.zip`  
**Purpose:** check the specific audit observations supplied with the handoff, correct safe packaging/documentation/test-harness issues, and record the remaining integration blockers without overstating completion.

## 1. Confirmed and corrected small issues

1. **Generated host executable removed.** Removed `code/3_DEVICE_board/daemon/poultryd`, an x86-64 host executable (806,944 bytes) that does not belong in a source handoff. No source files, tests, fixtures, or historical source folders were removed.
2. **Two HAL compiler warnings fixed.** In the active consolidated tree, `code/3_DEVICE_board/daemon/hal/hal_test.c`, split two compressed statements that triggered `-Wmisleading-indentation`. The active HAL harness now builds with `gcc -std=c11 -Wall -Wextra -Wpedantic -Werror *.c -o /tmp/poultry_hal_test -lm` and passes 11/11. The historical snapshot `code/3_DEVICE_board/C_daemon/task5_hal/hal_test.c` was not changed; it is not part of the active consolidated build.
3. **HTTP documentation corrected.** `code/3_DEVICE_board/daemon/http/API.md` no longer says the current suite is 170 checks. It records 269 as the previous complete fixed-port run and explicitly notes that Fix 7's dynamic-port rerun did not complete. Therefore 269 is historical evidence, not a current pass of the latest harness.
4. **Handoff summary corrected.** `README_START_HERE.md` and `FIX_PROGRESS.md` now distinguish completed daemon/agent work from still-open backend, website, HMI/LAN, FPGA, PetaLinux, and hardware integration.

## 2. What is present and verified in the project

The active consolidated daemon tree contains the real HAL/storage integration, 16-fan core, versioned settings merge, real HTTP server/engine linkage, alarm/power/feed wiring, PL heartbeat logic, 27-channel simulator map, and the 6b–6e2 cloud-agent/daemon contract work. The current test reruns recorded below verify many of those modules in simulation.

Fix 7 also changed Apps Script: it persists the latest uploaded `state` JSON in a singleton `device_state` sheet and gives telemetry samples an independent deduplication cursor. Thus it is not accurate to say `code.gs` is byte-for-byte unchanged. However, this is a limited state-snapshot addition, **not** completion of the website-facing backend contract.

## 3. Integration issues still present in source

### Backend / website

- `code.gs` `HANDLERS` currently contains `sync`, `telemetry`, `events`, `pull`, `applied`, `command`, `setting`, `status`, and `recent`. It does not implement the website's `settings_get`, `settings_put`, `command_status`, `alarms`, `logs`, or `board` actions.
- Backend errors are still returned under `err` in several paths; the website expects `error`. `hStatus_()` does not return the website's expected `role` field or flatten the latest state snapshot into the dashboard's expected top-level fields.
- Backend command allow-list and payload shape still differ from the website's `type` + `params` requests. The backend expects `cmd` + `args`.
- Website `config.js` still has `MOCK: true` and an empty `APPS_SCRIPT_URL`. `app.js` still calls the missing actions, expects the website-specific commands, and formats timestamps as milliseconds while the daemon/cloud contract uses epoch seconds.
- Therefore the dashboard-to-cloud/backend path is still not end-to-end usable. Fix 7's state snapshot storage does not resolve these blockers.

### HMI / LAN

- The UART HMI bridge and LAN/Modbus test programs pass against their included mock daemon. The HMI README still describes `/api/v1/state`, `/api/v1/settings`, and `/api/v1/command`, which do not match the consolidated daemon's `/api/state`, `/api/settings`, and `/api/command` API.
- The README explicitly says the ETH_CTRL service itself is not implemented; LAN/Modbus tests therefore do not prove integration with the production daemon.

### Cloud agent / device

- Fix 6e2 is present: the agent uploads state plus sampled sensor telemetry; Apps Script persists the latest state snapshot.
- Fix 6f (`board` details upload) and Fix 6g (faster pull while a command is pending) remain TODO in `FIX_PROGRESS.md`.
- `gen_stop` remains HTTP 501 pending the owner's decision on whether the board or the generator's own AMF controller stops the engine. Do not guess this safety behavior.

### FPGA / PetaLinux / hardware

- The archive's Vivado and PetaLinux sources have not been verified through synthesis, timing closure, XSA generation, PetaLinux build, boot, or board I/O tests in this environment.
- Pinout, MYIR board preset, XSA-derived addresses, PHY address, UART routing, sensor register map, failsafe safe-pattern/hold masks, and physical ATS/generator semantics require authoritative owner/board data.
- Live Google Apps Script deployment, Sheets quotas/triggers/MailApp, and BusyBox wget behavior remain unverified.

## 4. Test results from this audit

| Suite | Result in this audit | Qualification |
|---|---:|---|
| Core | 92/92 passed | active consolidated daemon tree |
| HAL | 11/11 passed | additionally compiled with `-Wall -Wextra -Wpedantic -Werror`; zero warnings |
| Alarm / power / feed modules | 46/46 passed | module unit suites |
| Storage | 44/44 passed | CSV backend; SQLite-specific cases skipped because this test build did not enable `HAVE_SQLITE3` |
| Main daemon loop | 357/357 passed | real HAL + storage test build |
| `poultryd --sim --selftest` | passed | simulator mode only |
| Apps Script mock harness | 71/71 passed | Node mock, not live Google Apps Script |
| Cloud-agent mock integration | 117/117 passed | current agent source against mock daemon/cloud |
| HMI UART | 50/50 passed | mock daemon / pseudo-terminal test |
| LAN HTTP/Modbus | 74/74 passed | mock daemon, not production `eth_ctrl` integration |
| Apps Script syntax | passed | `node --check < code.gs` |
| Python syntax | passed | `py_compile` on agent integration and HMI/LAN test scripts |
| Real agent + real daemon simulator integration | **not completed in this audit** | command exceeded its execution limit; previously reported Fix 7 44/44 is historical only |
| HTTP API integration | **not completed in this audit** | previous Fix 7 dynamic-port run timed out; earlier 269/269 fixed-port result is historical only |
| Aggregate `make test-all` | **not completed** | do not infer a pass from independent suite results |

## 5. Scope / preservation

- No application source module, data file, project folder, or historical report was removed.
- The one removed file is the specifically flagged generated host executable `daemon/poultryd`; it is reproducible from source and unsuitable as a target-board binary.
- Test-generated binaries and `__pycache__` created during this audit were cleaned from the handoff copy.
- This audit does **not** claim that all 119 external checklist items are fixed. The exact 119-row checklist was not included as a separate machine-readable list in the ZIP; statuses above are based on the source tree and its included review/fix documentation.

# Fix 6f — Full handoff audit and verification repairs

**Base:** `POULTRY_AI_HANDOFF_fix6e1.zip`  
**Scope:** preserve the existing project and all existing features; repair issues found by a clean audit; improve repeatability of the supplied test harnesses.  
**No original source tree, module, feature, dataset, or historical change log was removed.**

## 1. Defects found and corrected

### 1.1 HTTP server strict-build failure
- **File:** `code/3_DEVICE_board/daemon/http/main/http_server.c`
- **Problem:** `-Wall -Wextra -Werror` failed because `snprintf(c->method, ..., "%s", line)` triggered GCC `-Wrestrict`: `line` points into the input buffer member of the same connection object.
- **Fix:** after the existing method-length validation, copy the token including its NUL terminator with `memcpy`. The source and destination are distinct members of `conn_t`; the bounds check is retained.
- **Verification:** daemon main-loop test binary and simulator compile cleanly with `-Werror` after this change.

### 1.2 HTTP integration test left orphan daemons
- **File:** `code/3_DEVICE_board/daemon/http/tests/test_http.sh`
- **Problem:** each test server is launched under `setsid`, but the EXIT trap killed only the launcher PID. Child daemons could survive a timeout/abort, retain ports, and contaminate later runs.
- **Fix:** cleanup now terminates the complete process group for every server, escalates to KILL if needed, and removes the temporary directory. EXIT performs cleanup; HUP/INT/TERM now exit with conventional status codes so cleanup runs once and the script cannot continue against a removed temporary directory.
- **Verification:** interrupted runs no longer leave the test daemon process groups running (check with `pgrep` after the run).

### 1.3 HMI/LAN self-test hard-coded ports
- **File:** `code/3_DEVICE_board/E_hmi_lan/tools/selftest.py`
- **Problem:** the test always used ports 8080/8081/1502. If any port was already occupied, the mock daemon failed to start but the bridge/client still ran, producing misleading downstream failures and a traceback.
- **Fix:** allocate three free loopback ports, pass them explicitly to `mock_daemon.py`, `hmi_bridge`, and `lan_test_client.py`; verify the mock's startup-ready line; close test resources during teardown.
- **Verification:** complete UART HMI and LAN HTTP/Modbus suites passed on dynamically allocated ports.

### 1.4 HTTP connection-slot stress test startup race
- **File:** `code/3_DEVICE_board/daemon/http/tests/test_http.sh`
- **Problem:** the test checked the ninth client after only 0.5 s, which could race the server's accept loop while eight partial requests were still in the listen backlog.
- **Fix:** allow 1.0 s for the event loop to accept all eight partial requests before checking that the ninth receives 503.
- **Verification:** re-run result is recorded below; if the environment still cannot deterministically saturate the listener, report the exact result rather than claiming it passed.

## 2. Files added/updated

- Added `CHANGES_FIX6f.md` (this report).
- Updated `FIX_PROGRESS.md` with this audit pass and remaining integration boundaries.
- Updated `README_START_HERE.md` so the top-level status reflects Fix 6e1 and this audit, instead of the older Step-6-started summary.

## 3. Verification results

The following were executed in the provided Linux container. Each listed component suite was run individually; the top-level `make test-all` command was also attempted but exceeded the 300-second execution window while the long HTTP suite was running, so aggregate completion is not claimed:

| Area | Result |
|---|---:|
| Core | 92/92 PASS |
| HAL | 11/11 PASS |
| Modules (alarms, power, feed) | 46/46 PASS |
| Storage | 44/44 PASS (SQLite-specific scenarios skipped by the suite because the storage test binary was built without `HAVE_SQLITE3`) |
| Daemon main loop | 357/357 PASS |
| Daemon simulator self-test | PASS |
| HTTP API integration | 269/269 PASS after increasing the accept-loop wait to 1.0 s for the eight-stalled-client saturation case. A later aggregate `make test-all` attempt exceeded the execution window during the HTTP suite; it was terminated by the environment, not reported as a code/test assertion failure. |
| Cloud Apps Script mock harness | 65/65 PASS |
| Cloud agent mock integration | 111/111 PASS |
| Cloud agent against real `poultryd --sim` | 42/42 PASS |
| UART HMI + LAN HTTP + Modbus | 50/50 UART and 74/74 LAN PASS |
| Website JS syntax | `node --check` PASS |
| Apps Script syntax | `node --check` on a temporary `.js` copy PASS |
| Python source compilation | `compileall` PASS |

The cloud Apps Script harness intentionally prints a stack trace while exercising its malformed-JSON case; it catches the exception and reports `garbage body handled` PASS. This is expected test output, not a failing test.

## 4. Not claimed as complete / external dependencies

This ZIP is a corrected and tested software handoff, **not a certified livestock life-safety controller**. The following are not verifiable in this container and remain open:

1. Real MYIR MYC-Y7Z020-V2 board, GPIO/AXI wiring, relay polarity, sensor bus, watchdog, RTC, buzzer, contactors, and hardware failsafe behavior.
2. Vivado synthesis/implementation, bitstream, pin constraints, timing closure, and physical FPGA verification. Pin/register assignments must not be guessed.
3. PetaLinux target build/deployment and BusyBox behavior on the actual image.
4. Real Google Apps Script deployment, live spreadsheet, outbound email quotas/triggers, and end-to-end cloud connectivity.
5. **Fix 6e2 remains outstanding:** agent `-S` reads and enriches `/api/state`, but the periodic sync body does not yet upload that state. Current `code.gs` `hSync_` does not persist a `req.state` snapshot. Completing this properly requires a defined cloud storage/read API and corresponding tests; it is not silently represented as complete.
6. `gen_stop` remains intentionally unimplemented (HTTP 501) pending the owner's physical generator-stop semantics / safety decision.
7. Owner decisions listed in the existing `CHANGES_FIX*.md` and `review/17_INFO_NEEDED_FROM_OWNER.md` remain decisions, not assumptions to invent.

## 5. Safety and compatibility notes

- No existing features or source modules were intentionally removed.
- No hardware pin, relay polarity, device address, network endpoint, or generator stop behavior was invented.
- Test-only generated executables and Python cache files are not included in the final ZIP unless they were already present in the input archive.
- Existing historical review reports and prior change logs are retained as history; this report supersedes their older top-level status summaries only where explicitly stated.

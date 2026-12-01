# 18. FIX9 independent re-check (done by Claude, after FIX9 was delivered)

Environment: Linux, gcc 13, node 22, python 3.12. No Vivado, PetaLinux, simulator, browser/jsdom, BusyBox, real Google or hardware. All numbers below were run by the checker in its own session on a clean unpack.

## 1. Results of the checker's own runs

| Suite | Result |
|---|---|
| core | 92/92 PASS |
| HAL | 11/11 PASS |
| alarms / power / feed | 13 / 17 / 16 PASS |
| storage (CSV) | 45/45 PASS (AUDIT_FIX9 says 50; SQLite untested) |
| main loop (`test-main`) | 357/357 PASS, simulator `--selftest` PASS |
| **HTTP (`test-http`)** | **268 PASS, 1 FAIL** (stale assertion, see P2). Takes about 5 minutes; run it detached |
| `code.gs` harness | 144/144 PASS |
| website static contract test | 12/12 PASS; `node --check app.js` OK |
| agent vs mock backend (`agent_it.py`) | 119/119 PASS |
| agent vs real daemon in sim (`agent_real_it.py`) | 44/44 PASS (AUDIT_FIX9 said it did not complete) |
| `eth_ctrl` tests | 9/9 PASS |
| LAN client part of `tools/selftest.py` | 74/74 PASS (against the old mock) |
| **UART part of `tools/selftest.py`** | **2 PASS, 48 FAIL** (see P3) |
| `make test-all` as one command | exceeds a 10 minute tool window; run suites separately or detached |

Not run by anyone: Vivado/xsim/Icarus, PetaLinux, ARM cross build, SQLite build, browser or jsdom test of the website, live Google, BusyBox, hardware.

## 2. Problems found (each has a number used in the master prompt)

**P1 (BLOCKER, function): website settings cannot reach the board.** `code.gs` stores and queues a versioned full settings document, but `agent.c` rejects it (`settings_document` is refused) because nothing translates the contract-E settings JSON into the daemon's native settings schema. Result: Fan settings and Setpoints pages cannot change the board. Commands (feed, light, fan mode, ack) work. AUDIT_FIX9 itself says this is the most important software blocker.

**P2 (test): stale assertion in `daemon/http/tests/test_http.sh` line 388.** The source enum was renamed in FIX9 (`SRC_LOCAL_AUTO=0, ONLINE_WEB=1, UART_HMI=2, ETH_CTRL=3`, text in the event is now `source %d` with those numbers). The test still expects `source 2` for cloud and `source 3` for HMI ("LOCAL rank"). Update the expectations to names or new numbers; do not weaken the test.

**P3 (test, HMI): UART self-test is broken.** `tools/selftest.py` starts `hmi_bridge` without the now-required `-d <device>` and `-k <mode-0600 token file>`; its mock daemon still speaks the old `/api/v1/...` API. The bridge itself was rewritten (canonical routes, token-bound `UART_HMI`, partial settings refused). `CHANGES_FIX9_W5` admits 50/50 is not a fresh result. The UART bridge is therefore effectively untested. Modbus TCP is not implemented (documented).

**P4 (BLOCKER for the board build and safety): 11 real defects found by an earlier audit branch are NOT in FIX9.** Evidence checked in FIX9: (a) `http_server.c` still has `since > 4294967295L`, always false with a 32-bit `long`; with `-Wextra -Werror` the **ARM board build of poultryd fails**; (b) `install.sh` only prints a note on a SHA256SUMS mismatch and installs as root anyway; (c) `hal_clock.c clock_set_system` has no `EOVERFLOW` guard, so a `sync_clock` after 2038 wraps to 1901 on a 32-bit `time_t`; (d) `update.sh` uses the GitHub release tag in a URL and file names without validation; (e) `agent.c` passes pointers into two different string literals (`"{}"`, `"{}"+2`), which is undefined behaviour and is refused by clang `-Werror`. Others from that audit: `web/app.js` unescaped values in HTML (XSS) (FIX9 `app.js` was rewritten; it uses `esc(` 13 times, **not verified against hostile data**), command wait that ignores `rejected/expired/unknown`, `refresh()` crash when `settings_get` fails, `agent.conf.example` missing the explanation that `daemon_token` must equal `token_cloud`, `lan_test_client.py` shadowing the `http` module. The older branch's files are in `reference_older_branch/` (full audit text in `PROJECT_AUDIT_REPORT.md`).

**P5 (FPGA, not simulated): failsafe RTL review** (`A_vivado_fpga/task1_build_and_pins/rtl/poultry_failsafe.v`).
- Good: 32 bits; masks match the contract bit map (HOLD_MASK `0x0680_0000` = GEN_START, EB, GEN contactors; FORCE_VALUE `0x0003_00FF` = F01..F08 + ALARM + BUZZER; PAD/HEATER/FEED/LIGHTS forced off); overlap check; 10 s timeout fits `int`.
- **One single heartbeat edge ends failsafe.** The original requirement was: return to normal only after the heartbeat is stable for a configurable time. A glitchy or half-dead controller can toggle in and out of failsafe.
- The `estop_ok` input and `alarm_force` output of the original Task 2 were removed. Decide and document where e-stop and an alarm output come from.
- At power-up (before the first heartbeat) `hold_valid=0`, so the hold bits follow the live `relay_in`, which is the AXI GPIO reset value (0). If output 0 means contactor open, EB power is dropped until Linux has booted. EB/GEN polarity and default are an owner fact; add a `HOLD_RESET_VALUE` parameter and document it.
- No testbench run (no Icarus/Verilator/xsim here). `failsafe_PLACEHOLDER.v` is still in the folder; make sure `build.tcl` can never select it.

**P6: 66 items in AUDIT_FIX9 are `PARTLY`, 7 `BLOCKED-OWNER`, 3 `NOT RUN`.** Open `AUDIT_FIX9.md` section 'ledger': B-5, B-7, B-11, B-13..B-16, F-C1..C3, F-J2, J4, J8, J9, J10, J12, J14, J16, J19, D-A*, D-B*, and others. The ledger shows PARTLY wherever a static check was the only evidence. Each PARTLY item must either be completed with a real test or be moved to BLOCKED-OWNER with the exact missing fact.

**P7 (test): website has only a static contract check (12).** The older branch had a jsdom test (70 checks incl. hostile data and end-to-end through the real `code.gs`); it is in `reference_older_branch/web/test/web_test.js`. It needs `npm install jsdom` (no network was available to the checker).

**P8 (process): `make test-all` does not finish inside a normal tool window** because `test-http` takes about 5 minutes. Split into `make test-fast` and `make test-http`, and add an end-to-end script that runs each suite detached with a timeout.

**P9 (hygiene): two device trees exist** (`C_daemon/` original zips, `daemon/` the live tree). Mark `C_daemon/` archived (README) or remove it from the build instructions so nobody edits the wrong one. Keep the package free of binaries, `build/` and `__pycache__` (FIX9 is clean; keep it that way).

**P10 (docs):** README/AUDIT numbers differ from real runs (storage 50 vs 45; HTTP 269 vs 268+1 fail). Update after fixes.

## 3. Things that are good and must not be broken
Contract API on the daemon; token-bound command sources; 16-fan core; settings merge with `base_version`; alarms/power/feed wired; heartbeat only on healthy ticks; `gen_stop` returns `not_applicable_amf` by default; agent follows the contract; `code.gs` has all actions the website calls (`status, settings_get, settings_put, command, command_status, alarms, logs, board`), `error` + `role` in every reply; `eth_ctrl` with keys, rate limit and lockout; failsafe masks match the contract.

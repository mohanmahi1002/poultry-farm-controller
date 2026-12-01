# 10. Test results (what was actually run)

Environment: Linux sandbox with gcc 13.3, make, node 22, python 3.12. **Not available:** Vivado, PetaLinux, Vitis, iverilog/verilator, tclsh, shellcheck, BusyBox, sqlite3 headers, an ARM cross compiler, real Google, real hardware.
All tests were run on a scratch copy; no source file was modified.

## A. Each part against its OWN tests

| Part | Command used | Result |
|---|---|---|
| Task 4 core | `make test` (flags `-Wall -Wextra -Wpedantic -Werror`) | **50/50 PASS** |
| Task 5 HAL | compile all `.c`, run `hal_test selftest` | **10/10 PASS** (2 `-Wmisleading-indentation` warnings in `hal_test.c`; code compiles) |
| Task 7 modules | `make test` | alarms 12/12, power 14/14, feed 14/14 **PASS** |
| Task 6.1.1 storage | `make -f storage.mk test-storage` in an assembled tree (needs `../core`, `../hal`) | **25/25 PASS**; SQLite scenarios skipped (no `sqlite3.h`), CSV backend only |
| Task 6.1.2 main loop | `make -f daemon/main/main.mk test-main`, `sim`, `./poultryd --sim --selftest` | **64/64 PASS**, SELFTEST PASS, **only against its own stub HAL and stub storage** |
| Task 6.2 HTTP + deploy | `make test` (`tests/test_http.sh`) | **53/53 PASS** against a mock engine; core test skipped (core not present); ARM build impossible (no cross compiler) |
| Task 8 `code.gs` | `node test/gas_harness.js` | **65/65 PASS** on an in-memory Apps Script mock; `node --check` OK on a `.js` copy |
| Task 8 agent | build + `python3 agent_it.py` (original sibling layout `cloud/agent` + `cloud/test`) | builds clean with `-Werror`; **29/29 PASS** with real wget and curl against local mocks |
| Task 10 | `python3 tools/selftest.py` (builds `hmi_bridge`) | UART client 50/50, LAN client 74/74 **PASS** against `mock_daemon.py` |
| Task 9 website | `node --check web/app.js` | syntax OK; not run in a browser or against a backend |
| Task 1 / 2 / 3 | static read only | **not run** (tools missing); see `13_DEVICE_REVIEW.md` |

## B. INTEGRATION tests (the parts together): these FAILED

| # | Attempt | Result |
|---|---|---|
| I-1 | Build `poultryd` from 6.1.2 using the REAL Task 5 HAL (`HAL_SRCS=...`) | **Compile errors** in `hal_glue.c` (details in `13_DEVICE_REVIEW.md` D-C3) |
| I-2 | Build 6.1.2 with the REAL 6.1.1 storage via `main.mk` (`-include ../storage/storage.mk`) | `make: No rule to make target 'daemon/main/../storage/cmdq.c'` (lazy `MAIN_DIR`) |
| I-3 | Link Task 6.2 `http_server.c` with the 6.1.2 daemon | Not possible: different `daemon_api.h` (compared line by line) |
| I-4 | Cloud agent against 6.2 daemon API (by reading both) | Auth header, verb, query names and JSON field names differ |
| I-5 | Web `app.js` against `code.gs` (by reading both) | 4 of 6 actions do not exist; error key differs; command names differ |
| I-6 | Task 1 `build.tcl` + Task 2 `failsafe.v` (by reading both) | Port names, widths and safe behaviour differ |

## C. How to repeat the tests

```
# core
cd daemon-task4/daemon && make test
# HAL
cd task5_hal && gcc -std=gnu11 *.c -o hal_test -lm && ./hal_test selftest
# modules
cd TASK7/daemon && make test
# storage (needs daemon/core and daemon/hal siblings)
cd daemon/main && make -f storage.mk test-storage
# main loop with its stubs
make -f daemon/main/main.mk test-main && make -f daemon/main/main.mk sim && mkdir -p sim_data && ./poultryd --sim --selftest --config daemon/main/tests/stubs/sim/daemon.json
# http
cd 6.2/daemon && make test
# cloud
node cloud/test/gas_harness.js ; (cd cloud/agent && make) ; python3 cloud/test/agent_it.py
# hmi/lan
python3 task10/tools/selftest.py
```


---
## Fix 9 rerun summary (2026-11-22)

See `../AUDIT_FIX9.md` for all exact command paths and limitations. Fresh results: Apps Script mock 144/144; website static contract 12/12; agent mock 119/119; core 92/92; HAL 11/11; modules 46/46; CSV storage 50/50; daemon main 357/357 + sim self-test; ETH_CTRL loopback 9/9. Strict agent/HMI/ETH C build and JS/shell syntax checks passed. The real-agent rerun and the long HTTP suite timed out; no full HTTP or whole-system pass is claimed. Hardware, live Google, browser end-to-end, ARM/BusyBox, SQLite target and Vivado/PetaLinux remain NOT RUN.

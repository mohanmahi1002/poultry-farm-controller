# Project audit report: Poultry AI Handoff

**Date:** 2026-11-22. **Scope:** the whole package: website, `code.gs`, daemon (core, HAL, modules, storage, main loop, HTTP), cloud agent, HMI/LAN bridge, deploy scripts, Python tools and docs. Vivado/PetaLinux files were read but not built: no tools here, and their open items need owner decisions.

**Bottom line:** I found and fixed 11 real defects. Every part that can be built or run on this PC now builds or passes. **The system is not ready to deploy yet.** That is not because of these defects. It is because of the planned integration work that is still open (Fix plan Steps 6e–12) and because nothing has been tested on the board yet.

## 1. Test environment (and its limits)
This Windows PC has no gcc, make or Linux runtime (WSL has no distro installed). What I used instead:
- **Clang (via Zig 0.17, in a throw-away venv, not installed in the system)** to compile every C target with the project's own flags (`-Wall -Wextra [-Wpedantic] -Werror`) for **x86-64 Linux** and for **32-bit ARM Linux** (`arm-linux-gnueabihf`, the board's ABI).
- **Native Windows builds** of the pure-C11 suites (core, modules), so they really run.
- Node 22 for `code.gs` (existing harness) and the website (new jsdom test). Python 3.11 + pyflakes for the tools.

**I could not run these here** (they need Linux): storage, HAL, `test_main`, `poultryd --sim --selftest`, `test_http.sh`, `agent_it.py`, `agent_real_it.py`, the HMI `selftest.py`. They compile cleanly. Run `cd code/3_DEVICE_board/daemon && make test-all` on a Linux PC to confirm them.

## 2. Issues found and fixed
| # | Sev. | Where | Problem | Fix |
|---|---|---|---|---|
| 1 | **High (security)** | `web/app.js` | About 20 backend values were put into HTML without escaping: fan id, every `value="…"` in the Fans/Setpoints forms, `role`, `rssi`, target, and the cycle preview. A hostile value from the board/cloud (for example, anyone holding the device key) could run script in the operator's browser and read the access key from `localStorage`. | All are escaped now. `gauge()` formats only real numbers (a non-number used to crash the dashboard). |
| 2 | **High (build)** | `daemon/http/main/http_server.c:926` | `since > 4294967295L` is always false when `long` is 32 bits, which it is on the ARM board. `-Wextra -Werror` stops the **board build** of `poultryd`. The PC build never showed this. | Compare as `unsigned long long`. Behaviour is unchanged. |
| 3 | **High (safety)** | `daemon/http/deploy/install.sh` | A `SHA256SUMS` **mismatch** only printed a "note", and the package was still installed as root. | A mismatch now stops the install. `install.sh` itself is exempt (the owner is told to edit it). Override: `POULTRYD_SKIP_SHA=1`. Tested in a staging root: clean, tampered binary, tampered `update.sh`, edited `install.sh`, both checksum file formats. |
| 4 | Medium (UB) | `D_cloud_agent/agent/agent.c:1142` | `js_obj_set(…, "{}", "{}" + 2, …)` passes begin/end pointers into **two different string literals**. C does not promise these are one object. GCC merges them by luck; Clang `-Werror` refuses the line. | One `static const char empty_obj[]`. |
| 5 | Medium | `daemon/hal/hal_clock.c` `clock_set_system` | With a 32-bit `time_t`, a `sync_clock` value after 2038 (the API accepts values up to 2099) wraps negative and sets the clock to 1901. | Values that do not fit are refused with `EOVERFLOW`. The error is already reported to the command result. |
| 6 | Medium | `code.gs` `configRowFromBoard_` | Operator precedence: `a \|\| b \|\| c !== undefined ? x : y`. A board config event that carried `msg` was stored as `result = "old=undefined"`. | Parenthesised. 3 harness checks added (msg / old / neither). |
| 7 | Medium | `web/app.js` `run()` | Only `failed` ended the command wait. `rejected` / `expired` / `unknown` (which the backend uses) spun for the full 180 s. | All terminal states end the wait and show the reason. |
| 8 | Medium | `web/app.js` `refresh()` | Fans/Setpoints dereference `SET`. When `settings_get` fails (it always does against today's `code.gs`), the page crashes and stays blank. | A clear message is shown instead. |
| 9 | Low (hardening) | `daemon/http/deploy/update.sh` | The release tag from the GitHub API is used in a URL and in file names without any check (`/`, `..`). | Only `A-Z a-z 0-9 . _ -` are allowed, and no leading dot. Tested. |
| 10 | Low (deploy) | `agent.conf.example` | `daemon_token` was commented out with no explanation. With the default `daemon.json` (`trust_loopback:false`), every agent call would get 401. | It is now documented that it must equal `token_cloud`. |
| 11 | Low (lint) | `lan_test_client.py`, `agent_it.py` | The `http` module was shadowed by a function and worked around with an `__import__` hack; there was an unused import. | Module alias; import removed. |

**Documentation updated:**
- `README_START_HERE.md` and `FIX_PROGRESS.md`: audit entries.
- Backend `README.md`: wrong `cloud/` layout; test count 65 → 68; daemon-API table marked out of date since Fixes 6b–6d; website incompatibility stated.
- Website `README.md`: live mode does not work yet; how to run the new test.

## 3. Test results (after all fixes, full re-run)
| Check | Result |
|---|---|
| Compile, x86-64 Linux, project flags + `-Werror` (core, HAL, 3 modules, storage, `poultryd`, `test_main`, agent, HMI bridge) | **10/10 OK** |
| Compile, 32-bit ARM Linux (board ABI), same flags | **10/10 OK** (#2 and #4 failed before the fixes) |
| `poultryd` for ARM with `-D_FILE_OFFSET_BITS=64 -D_TIME_BITS=64`, glibc 2.38 | OK |
| Core scenarios (run natively) | **92/92 PASS** |
| Modules: alarms 13, power 17, feed 16 (run natively) | **46/46 PASS** |
| `code.gs` harness (`node test/gas_harness.js`) | **68/68 PASS** (65 + 3 new) |
| Website (`node test/web_test.js web`, new) | **16/16 PASS**. On the original `app.js` the hostile-data run crashes |
| Install checksum gate (staging root, 5 cases) / update tag check (4 cases) | all as expected |
| Python: `py_compile` all 7 tools / pyflakes | OK / 1 cosmetic finding left (unused `e` in `mock_daemon.py`) |
| `sh -n` on all deploy/init/test shell scripts (6) | OK |

## 4. Remaining problems (not fixed here, on purpose)
These are planned work or need owner answers (`review/16_FIX_PLAN.md`, `review/17_INFO_NEEDED_FROM_OWNER.md`). They are beyond a safe fix pass.
1. **Website ↔ `code.gs` cannot talk** (C-1..C-6): different action names, `err` vs `error`, no `role`, command names/shape, ms vs s. Plan Steps 7–8.
2. **Agent state upload** (Fix 6e2, the next step in `FIX_PROGRESS.md`). The HMI bridge is still on `/api/v1` and the LAN `eth_ctrl` service does not exist (Step 9).
3. **FPGA / PetaLinux** (Step 10): 24 vs 27 outputs, unsafe placeholder failsafe, 2023.2 vs 2024.x tools, pins and DT addresses `TODO_FROM_XSA`. The old `gpio-agent` boot script must be disabled. None of this can be checked without Vivado.
4. **`gen_stop` returns 501** (owner question 7). `daemon.json.template`: only the `http` block matches what `poultryd` reads.
5. **Never run on the board, real Google, BusyBox wget or real Modbus.** Linux-only suites (section 1) still need a Linux run.
6. **Board build flags:** add `-D_FILE_OFFSET_BITS=64 -D_TIME_BITS=64` to the ARM build (PetaLinux 2024 glibc supports it). Otherwise the clock stops working in 2038. `daemon/http/Makefile` (ARM/dist) is still the old 6.2 layout and unusable.
7. **Update authenticity:** `update.sh` checks a SHA-256 fetched from the same place as the tarball. That catches corruption, not a malicious release; signing would be needed. `GITHUB_TOKEN` is passed on the curl/wget command line (visible in `ps`).
8. ~~Stale build outputs in the package~~ **DONE (with owner permission):** the 6 stale x86 Linux ELF binaries (`daemon/poultryd`, `daemon/core/build/test_core`, `daemon/modules/build/test_{alarms,feed,power}`, `daemon/storage/build/test_storage`) and their empty `build/` folders were deleted. `make` rebuilds them. A stale binary had already hidden a test break once (Fix 6e1).
9. Two copies of the device code exist: `C_daemon/` (original zips, unchanged on purpose) and `daemon/` (the fixed tree). Edit only `daemon/`.

## 5. Files changed
`code/1_WEBSITE_github_pages/web/app.js`, `…/README.md`, `…/test/web_test.js` (new), `…/.gitignore` (new) ·
`code/2_BACKEND_google_apps_script/code.gs`, `…/test/gas_harness.js`, `…/README.md` ·
`code/3_DEVICE_board/daemon/http/main/http_server.c`, `daemon/hal/hal_clock.c`, `daemon/http/deploy/install.sh`, `daemon/http/deploy/update.sh` ·
`code/3_DEVICE_board/D_cloud_agent/agent/agent.c`, `…/agent.conf.example`, `D_cloud_agent/agent_it.py` ·
`code/3_DEVICE_board/E_hmi_lan/tools/lan_test_client.py` · `README_START_HERE.md`, `FIX_PROGRESS.md`, `PROJECT_AUDIT_REPORT.md` (new).

# MASTER FIX PROMPT (FIX 10): Poultry Shed Controller

**How to use:** open a new OpenAI chat with the strongest model that has code execution and file tools. Attach `POULTRY_AI_HANDOFF_FIX10_BASE.zip`. Paste everything below the line as your first message.

---

## 1. Role and mission

You are a senior embedded-Linux, FPGA, C, Google Apps Script and web engineer. The attached ZIP is a real commercial **broiler poultry shed controller** (livestock life-safety). It was written by many AI agents and fixed over nine rounds; the latest round is FIX9. An independent re-check found that FIX9 is good but **not finished and not safe to deploy**. **Your mission: fix every problem listed in section 3, finish every item still marked PARTLY, prove each fix with a test you ran in this session, and deliver one new ZIP `POULTRY_AI_HANDOFF_FIX10.zip`.** Do not restart the project. Do not rewrite what already passes. Do not stop after one problem: keep going until every item is FIXED, or BLOCKED-OWNER with the exact missing fact written down.

The owner is a beginner on the board side (Windows 10, PuTTY, WinSCP, GitHub). Explain in **simple English**. Any PuTTY step: **one short command per line**, no long heredocs.

## 2. Read first (inside the ZIP)

1. `README_START_HERE.md`, `FIX_PROGRESS.md`, `AUDIT_FIX9.md` (its 119-item ledger and what FIX9 did), every `CHANGES_FIX*.md`.
2. `review/18_FIX9_RECHECK_FINDINGS.md` (**the problems you must fix, numbered P1..P10, with evidence**).
3. `docs/00_MASTER_PROMPT_ORIGINAL.md` (the owner's 16-section requirements: everything is judged against it), `docs/02_CANONICAL_SHARED_CONTRACT.md` (the single API/data contract), `review/14_CONNECTIONS_MATRIX.md`, `review/11..13_*REVIEW.md` (how to fix each ID), `review/15..17`.
4. `reference_older_branch/` (files from another branch that already contain fixes for P4 and a website test for P7; **reference only**, port the fixes into the live tree, do not copy whole files over newer code).

Live code: `code/1_WEBSITE_github_pages`, `code/2_BACKEND_google_apps_script`, `code/3_DEVICE_board/` (`daemon/` is the live tree; `C_daemon/` is the old archive), `D_cloud_agent/`, `E_hmi_lan/`, `A_vivado_fpga/`, `B_petalinux/`.

## 3. Problems to fix, in this order

**P1. Website settings cannot reach the board (BLOCKER).** `code.gs` queues a versioned settings document (`settings_put {settings, base_version}`), but `agent.c` refuses it (`settings_document`) because nobody translates contract-E JSON (`docs/02` section E) into the daemon's native settings schema (`daemon/storage/settings_schema.md`, v2). Implement the translation end to end:
 - Write one mapping table (contract-E field -> daemon field, units, ranges, defaults) in `docs/02` or a new `docs/SETTINGS_MAPPING.md`. Both sides must use it. Prefer doing the translation in the daemon (accept contract-E on `PUT /api/settings`, version, clamp, report `clamped[]`); if you do it in the agent, test it just as hard.
 - Never silently drop an unknown field: reject with a list of unknown keys.
 - Reverse path: after the daemon applies settings, the agent reports `applied_version`, `applied_at`, `clamped[]` and uploads the current settings so `settings_get` shows them.
 - Tests (must run and pass): settings change from the website fixture -> `code.gs` (Node) -> real agent -> real `poultryd --sim` -> `GET /api/settings` equals the change and unrelated fields stay unchanged; stale `base_version` -> 409 -> UI reload; clamped value reported; unknown key rejected; oversize document rejected; full 16-fan per-fan block; age curve; light program; feed schedule; pad, heater, power and limits blocks.

**P2. Stale HTTP assertions.** Fix `daemon/http/tests/test_http.sh` (line 388 and the neighbouring cloud line) to the new source enum (`SRC_LOCAL_AUTO=0, ONLINE_WEB=1, UART_HMI=2, ETH_CTRL=3`) without weakening anything, and add tests that the HMI token logs `UART_HMI`, the ETH token logs `ETH_CTRL`, and a caller cannot choose its own source. Result: `make test-http` = all pass.

**P3. HMI / UART tests are broken.** Rewrite `E_hmi_lan/tools/selftest.py` and `tools/mock_daemon.py` for the new bridge (`-d <device>`, `-k <mode-0600 token file>`, canonical routes `/api/state`, `/api/settings`, `/api/command`, 16 fans, `AUTO|MANUAL_ON|MANUAL_OFF`, partial settings refused). Restore at least the old 50 UART checks plus new ones, keep the 74 LAN checks, and **also run the bridge against the real `poultryd --sim`** (token bound to `UART_HMI`). Decide Modbus TCP: either implement a minimal read-only server with the register table from `docs/lan_api.md` and test it, or leave it clearly marked NOT IMPLEMENTED in every doc.

**P4. Port the 11 audit fixes (see `reference_older_branch/PROJECT_AUDIT_REPORT.md`).** Re-apply each in the live files and add a regression test or a build check:
 1. `daemon/http/main/http_server.c`: the `since` comparison must not use `4294967295L` on a 32-bit `long`; compare as `unsigned long long`. **Prove it** by compiling every C target with `-Wall -Wextra -Wpedantic -Werror` for 32-bit ARM (`clang --target=arm-linux-gnueabihf` or `arm-linux-gnueabihf-gcc` if available; otherwise `gcc -m32` with `-Wconversion` style checks and say what you could not run).
 2. `daemon/http/deploy/install.sh`: a SHA256SUMS mismatch must stop the install (override only with `POULTRYD_SKIP_SHA=1`, `install.sh` itself exempt). Test with a staging root.
 3. `daemon/http/deploy/update.sh`: validate the release tag (only `A-Z a-z 0-9 . _ -`, no leading dot, no `/` or `..`); never pass tokens on a command line visible in `ps` (use a header file or env).
 4. `daemon/hal/hal_clock.c` `clock_set_system`: refuse values that do not fit `time_t` (`EOVERFLOW`); ARM build flags `-D_FILE_OFFSET_BITS=64 -D_TIME_BITS=64` where glibc supports it.
 5. `D_cloud_agent/agent/agent.c`: replace the two-literal pointer trick with one `static const char empty_obj[]`.
 6. `web/app.js`: escape every backend value before it goes into HTML; terminal command states `rejected/expired/unknown/failed` must end the wait and show the reason; if `settings_get` fails show a message, not a blank page. Prove with a hostile-data test (P7).
 7. `agent.conf.example`: document that `daemon_token` must equal `token_cloud` in `daemon.json` (`trust_loopback:false`).
 8. `code.gs` `configRowFromBoard_` operator precedence: keep the parenthesised form and keep its 3 tests.
 9. `lan_test_client.py`: do not shadow the `http` module.
 10. Remove stale build outputs from the package (keep it clean).
 11. Update `daemon/http/Makefile` ARM/dist target to the current layout or delete the old 6.2 layout.

**P5. FPGA failsafe (`poultry_failsafe.v`, testbench, `build.tcl`).** (a) Leaving failsafe must require a **stable** heartbeat: for example N edges (default 3) with every gap <= 3 s over >= 5 s, all as parameters. (b) Restore or replace the `estop_ok` input and an `alarm_force` output, or document exactly where e-stop and alarm are handled. (c) Add a `HOLD_RESET_VALUE` parameter (default documented; owner must confirm EB/GEN polarity) so the EB contactor is not dropped at power-up before the first heartbeat. (d) The testbench must cover: heartbeat timeout, recovery needing stable heartbeat, glitchy heartbeat, hold bits keep last value, reset, mask overlap. Run it with Icarus Verilog or Verilator if you can install them; if you cannot, say NOT RUN and give exact `xsim` commands. (e) Make `build.tcl` fail if the placeholder failsafe or any `TODO_USER` value is selected. Never invent pins or the PS preset.

**P6. Finish the PARTLY items.** `AUDIT_FIX9.md` ledger: 66 PARTLY, 7 BLOCKED-OWNER, 3 NOT RUN. Go through all of them. Examples: B-5, B-7 (archive export to another spreadsheet or Drive), B-11 (GPIO read-back details in board upload), B-13, B-14, B-15, B-16 (Gemini proposals tab and approval flow, design stub allowed), F-C1..C3, F-J2, J4, J8, J9, J10, J12, J14, J16, J19 (complete the Fan settings and Setpoints editors for all fields in contract E; dashboard tiles for eth0/IPv4/gateway/DHCP/internet vs Apps Script reachability, commanded vs actual per fan, power and feed details, sensor age; board page with the GPIO table; session activity log), D-A*, D-B*. Each item ends as FIXED (with a named test), BLOCKED-OWNER (exact fact needed), or NOT RUN (needs hardware/tool, with the exact command for the owner).

**P7. Website test.** Add the jsdom test from `reference_older_branch/web/test/web_test.js` (adapt to current `app.js`): every page renders, no console errors, hostile data is escaped, roles lock controls (viewer / operator / admin), command stages, settings pending/applied/409, time shows `DD-MM-YYYY HH:MM:SS IST` and ISO `+05:30` for a known epoch, and an end-to-end run through the real `code.gs` in Node. If `npm install jsdom` is impossible in your environment, write the test so it runs on the owner's PC and say it was NOT RUN.

**P8. Test runner and timeouts.** Split `make test-all` into `make test-fast` (everything except HTTP) and `make test-http`; add `tests/e2e/run.sh` that runs each suite with its own timeout, detached when long, and prints one summary table. Never use `pkill -f` with a pattern that matches your own command line.

**P9. One live tree.** Add a README in `C_daemon/` saying it is archived and read-only, and make all build/test instructions point to `daemon/`.

**P10. Docs match reality.** Fix every test count in READMEs and audits after you run them. Update `README_START_HERE.md`, `FIX_PROGRESS.md`, `review/14_CONNECTIONS_MATRIX.md` (every row OK / UNVERIFIED / BLOCKED-OWNER with the test that proves it) and `review/15_MISSING_FEATURES.md`.

## 4. Non-negotiable rules

1. **Safety first.** Sensor lost -> safe fan pattern + alarm. Controller dead -> PL failsafe keeps fans ON and alarm ON; EB/GEN contactors hold their last value. Never 'all OFF on restart'. The old `gpio-agent` boot script must be disabled by the installer.
2. **Never invent** pins, FPGA/AXI addresses, Modbus registers/baud, MYIR presets, PHY address, QSPI partitions or datasheet facts. Use `TODO_USER` / `TODO_FROM_XSA`, make builds fail loudly while they remain, and list each in `docs/OWNER_REQUEST_LIST.md`.
3. The board is the brain: the daemon validates, clamps and saves every request and records the source as `ONLINE_WEB`, `ETH_CTRL`, `UART_HMI` or `LOCAL_AUTO` bound to tokens. Precedence: HOA (hardware) > safety > local HMI/Ethernet > web > AUTO.
4. Follow `docs/02`. If it must change, change it first, then all sides in the same commit, and report it.
5. Keep all passing tests passing. Never delete or weaken a test. Every fix needs a test that you **ran in this session**; quote the exact count.
6. Be honest: say what you did NOT test (hardware, live Google, Vivado, PetaLinux, BusyBox, SQLite, ARM runtime). Never claim a pass you did not run. If a command times out, split it and run it detached; do not guess.
7. Secrets never in GitHub or URLs; long random keys; config files mode 0600.
8. Keep the existing GitHub update flow, online/offline banners, command-stage UX and activity log.
9. Final ZIP must contain no binaries, `build/` folders or `__pycache__`.

## 5. Defaults you may use (the owner has not answered; mark each DEFAULT-ASSUMED and keep it configurable)

Tool version 2024.2 in one variable; failsafe pattern F01..F08 + alarm + buzzer, contactors hold; manual override default 4 h with `hold` for operator/admin; `power.engine_stop_mode` = `amf` (default) or `board`; feed motors M1 and M4 only; 1 to 4 sensors; settings = full document + `base_version`.

## 6. How to work

Work in a copy; fix one problem at a time: edit -> run its tests -> run the neighbouring suites -> record the item in `FIX_PROGRESS.md` -> next. Prefer small reviewable edits and regression tests; for important logic temporarily break it and confirm a test fails. If a reply is too short for a phase, finish a coherent slice, write exactly where you stopped, and continue. Do not skip problems. If something needs the owner or hardware, do everything around it and put the exact question in `docs/OWNER_REQUEST_LIST.md`.

## 7. Deliverables

1. `POULTRY_AI_HANDOFF_FIX10.zip` (clean source, docs, tests).
2. `AUDIT_FIX10.md`: status of P1..P10 and all 119 review IDs plus the 26 connection rows (`FIXED (test name)`, `PARTLY`, `BLOCKED-OWNER`, `NOT RUN`), exact test counts and commands, the list of assumed defaults, and one honest paragraph on what is proven only by simulation.
3. A short 'next bench steps' list for the owner in simple English.

Start now: read the files in section 2, give a one-screen plan, then begin with P1.

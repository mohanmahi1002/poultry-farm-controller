# 16. FIX PLAN: ordered steps, who does what, how to know it works

Rules for whoever executes this plan (human or AI):
1. Work in a copy of `code/`. Keep each original tested part passing (their tests are the regression suite).
2. **Do contract first** (Step 0). Do not change two sides of an interface differently.
3. One step = one branch/commit = tests re-run, results pasted. Do not start the next step with a failing test.
4. Never invent pins/addresses/registers: use `TODO_USER`. Safety first: when unsure, fans ON + alarm.
5. Reply to the owner in simple English; PuTTY commands one per line, no long heredocs.

## Step 0. Freeze the contract (1 hour of review by owner)
Owner reads `docs/02_CANONICAL_SHARED_CONTRACT.md`, answers `17_INFO_NEEDED_FROM_OWNER.md`, approves or edits. Result: contract v1.0 frozen. Also decide the tool versions (D2).

## Step 1. Build one daemon tree and make it compile (BLOCKERS D-C5.1, D-C5.2)
Create `daemon/{core,hal,storage,modules,main}` from the task folders. Fix `main.mk` (immediate `MAIN_DIR`). Rewrite `hal_glue.c` for the real HAL.
Acceptance: `make test` in each sub-tree and `make -f main.mk test-main` all PASS **with real HAL + real storage**, `./poultryd --sim --selftest` PASS, `-Wall -Wextra -Werror` clean.

## Step 2. Extend the core to 16 fans with per-fan roles (D-C1.1..1.4, 1.7)
Per-fan `installed/role/mode`, mixed CYCLE/TEMP, stage groups, age-based lights, lead-fan setter. Acceptance: old 50 scenarios still PASS plus >= 20 new (16 fans; 10 installed; zero TEMP fans; mixed roles; MANUAL excluded; hot override only on CYCLE fans; light by flock day).

## Step 3. Settings schema v2 + storage (D-C4.1..4.3, C-6)
Implement contract E in `settings.c` (+ migration from v1), full-document `PUT` with `base_version`, `clamped` report, versions, per-fan block. Acceptance: storage tests extended: partial PUT keeps other fields; stale `base_version` -> 409; round trip JSON <-> struct; 16 fans; migration test.

## Step 4. One engine header, HTTP integrated, contract API (D-C5.3, D-C6.1..6.3, C-15)
Link `http_server.c` to the engine; add `/api/state`, `GET /api/command/<id>`, `POST /api/ack`; tokens -> sources `ONLINE_WEB/ETH_CTRL/UART_HMI/LOCAL_AUTO`; events with `epoch, oldest_seq, last_seq, ts, kind`. Acceptance: `tests/test_http.sh` (53) updated and PASS against the **real** engine in `--sim`; `curl` examples in `API.md` all work verbatim.

## Step 5. Wire in alarms, power, feed + heartbeat (D-C3.1..3.3, D-C5.4..5.6)
Order inside `daemon_tick`: read inputs -> core -> modules -> alarm engine -> merge outputs (decision order, stagger, min on/off) -> write outputs -> heartbeat only if tick healthy -> publish state/events. Persist counters. 27 channels in `io_map.json`. Acceptance: new integration scenarios in `--sim`: sensor lost -> fallback + CRITICAL alarm + buzzer; grid fail -> generator sequence -> transfer -> staggered restart; feed cycle with retry then alarm; heartbeat stops when the loop stalls (use a test hook).

## Step 6. Fix the agent to the contract (D-D1..D-D3, C-9..C-12)
Header, verb, query names, field names, flattened commands, `GET /api/command/<id>` polling, `state` upload, `board` upload, fast `pull` while a command is pending. Acceptance: `agent_it.py` rewritten against the **real daemon in sim** plus a Node fake of `code.gs` (reuse `gas_harness` mock). 29+ checks PASS; kill -9 the agent mid-forward -> no double execution.

## Step 7. Backend `code.gs` (B-1..B-14)
Implement per `11_BACKEND_codegs_REVIEW.md` section 4. Acceptance: `gas_harness.js` >= 100 checks PASS, including new actions; real-Google manual checklist done (owner).

## Step 8. Website (F-J1..F-J20)
Implement per `12_FRONTEND_REVIEW.md` section 6. Acceptance: headless browser (Playwright/puppeteer on the owner's PC or CI) loads each page against a fixture server built from contract fixtures; no console errors; stage banner sequence verified; role locking verified; time rendering verified.

## Step 9. HMI and LAN to the contract; build `eth_ctrl` (D-E1..E3, C-13, C-14)
Acceptance: existing 50 + 74 checks adapted and PASS against the **real daemon** in sim; new `eth_ctrl` tests: key required, rate limit, lockout, source recorded `ETH_CTRL`.

## Step 10. FPGA + Linux image (D-A1..A12, D-B1..B9, C-22..C-24)
Re-target tools, widen to 32 outputs, use Task 2 failsafe with HOLD/FORCE masks, run simulation, run `build.tcl` -> XSA, regenerate dtsi from the XSA, build PetaLinux, package `BOOT.BIN`. Acceptance: xsim PASS list; `write_bitstream` OK with WNS >= 0; board boots from SD first (not QSPI); `ls /dev/uio*`, `cat /proc/device-tree/...` show the PL; rollback verified.

## Step 11. Bench ladder on the board (never skip)
1) discovery commands + pin map table (owner); 2) outputs unloaded (LED/multimeter), HAL `io` blink; 3) lamps; 4) RS485 sensor with USB-RS485 then board; 5) heartbeat/failsafe test (stop `poultryd`, fans pattern turns on within 10 s, alarm ON); 6) pull-the-plug x 50; 7) real motors with HOA in a safe position; 8) generator/ATS dry run with contactors disconnected.

## Step 12. Long-run and Gemini
7-day soak with simulated sensor then real, daily log review; then Gemini proposal page (contract: proposals only, human approval, board clamps).

---
## Ready-to-paste prompts for round-2 agents (each agent receives: docs/00, docs/02, the relevant review file, and the relevant code folder)

**R2-A Daemon core/storage agent:** "Read docs/00 section 4-7 and 12, docs/02 sections A, D, E, and review/13 parts C1 and C4. Implement Steps 2 and 3 in `daemon/core` and `daemon/storage`. Keep existing tests passing, add the scenarios listed, do not touch other folders. Report tests run and not run."
**R2-B Daemon integration agent:** "Read docs/02 section B, C, review/13 parts C2, C3, C5, C6 and review/14 rows C-15..C-21. Implement Steps 1, 4, 5. Provide one `daemon/` tree, `Makefile`, `--sim` self-test, and updated `API.md`."
**R2-C Cloud agent + backend agent:** "Read docs/02 section C and F, review/11, review/13 part D, review/14 rows C-1..C-12. Implement Steps 6 and 7. Provide updated `code.gs`, `agent`, harness and integration test."
**R2-D Website agent:** "Read docs/00 section 10, docs/02 sections D, E, F, review/12. Implement Step 8 against fixture JSON; deliver `web/` + `fixtures/` + a headless test."
**R2-E HMI/LAN agent:** "Read docs/02 section C, review/13 part E. Implement Step 9."
**R2-F FPGA/PetaLinux agent:** "Read docs/02 section B, review/13 parts A and B. Implement Step 10; tools versions are given by the owner; never invent pins."
**R2-G Integrator (this AI or another):** after each agent returns, merge into one tree, run the ladder in review/14, update review files with PASS/FAIL, and give the owner the next manual test.


## Fix 9 implementation status

The W1–W10 work performed and current proof is tracked in `../AUDIT_FIX9.md` and the `../CHANGES_FIX9_W*.md` phase reports. Several work packages are source-implemented but not fully accepted: complete settings-document mapping, website browser test, long HTTP suite, real agent round-trip, target ARM/BusyBox, Vivado and PetaLinux, and live hardware. Continue only from remaining PARTLY / BLOCKED-OWNER / NOT RUN rows; do not repeat completed source work blindly.

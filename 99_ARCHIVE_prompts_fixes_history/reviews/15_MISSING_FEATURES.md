# Fix 10 current remaining work (supersedes older status snapshots below)

- Contract-E settings remain PARTLY implemented. `docs/SETTINGS_MAPPING.md` lists all supported mappings and rejected fields. Feed schedule, power engine-stop policy, stage groups, several pad/heater/RH/manual features need native persisted settings and real control-engine behavior.
- Real Google deployment and single combined browser -> Apps Script -> agent -> daemon path are not run.
- Browser jsdom test is present but NOT RUN because jsdom is not installed and external package download is unavailable.
- HMI passes mock and daemon-sim tests; no physical UART panel. Modbus TCP is NOT IMPLEMENTED.
- ETH_CTRL passes loopback tests only; physical Ethernet PHY not tested.
- FPGA failsafe RTL and block-design signals are updated, but no xsim/Vivado compile, synthesis, bitstream or hardware test. `estop_ok` and `alarm_force` pin assignments remain TODO_USER.
- PetaLinux 2024.2 source/installer configuration is not built or booted. No XSA or board-specific pin/AXI addresses.
- ARM cross build, BusyBox target checks, SQLite target run, power-loss bench test and generator/contactor behavior remain not run or owner blocked.

See `AUDIT_FIX10.md` for the 119-item ledger, 26 connection rows, commands, counts, and exact owner actions.

---

# 15. Master prompt checklist: what exists, what is partial, what is missing

Legend: **DONE** = implemented and tested in isolation; **PARTIAL** = exists but incomplete or not integrated; **MISSING** = absent; **N/T** = cannot be tested without hardware/tools. "Integrated" means usable end to end.

| Master prompt item | Status | Where / note |
|---|---|---|
| 3. Board is the brain (local daemon, 1 s tick, offline control) | PARTIAL | Core + loop + storage exist and pass tests; not integrated with real HAL; no HTTP linked |
| 3. Resume AUTO after reboot, never all OFF | PARTIAL | Designed and tested in sim (6.1.2/6.1.1); old `gpio-agent` must be disabled (D-B6) |
| 3. Settings versioned, board keeps own copy, "applied at" | PARTIAL | Storage has revision + atomic save; cloud has no settings store (B-5); API semantics (D-C4.1) |
| 3. Command source recorded (4 sources) | PARTIAL | Different enums (see matrix) |
| 3. Precedence HOA > safety > HMI/ETH > web > AUTO | PARTIAL | cmdq precedence exists (local over cloud); HOA is hardware; HMI/ETH tokens missing |
| 3. MANUAL expiry (default 4 h) + hold | PARTIAL | Expiry exists (default 30 min, max 4 h); no hold flag |
| 4. 16 fans, per-fan installed/role/mode | **MISSING** | Core max 8 and one global mode |
| 4. Website warning if zero TEMP fans | DONE (UI) | in `app.js`; roles list must change |
| 4.1 CYCLE X/Y, next change mm:ss, start ON, stagger, restart on change | DONE (core, 8 fans) / DONE (UI preview) | core scenarios; UI `cycleState` |
| 4.1 Hot-cooling override | DONE (core) | for all fans (spec: CYCLE fans only) |
| 4.2 TEMP fans one by one, target/curve, step, hysteresis, min on/off, start delay, rotation | DONE (core) | stage grouping missing |
| 4.2 Humidity influence (optional) | DONE (core) | UI missing |
| 4.2 Sensor invalid -> fallback pattern + alarm | PARTIAL | core fallback yes; alarm not wired (modules unwired) |
| 4.2 Fan-failure alarm (temp rising while all ON) | PARTIAL | core heuristic; not raised to alarms |
| 4.2 Critical heat override | DONE (core) | alarm not wired |
| 5. Cooling pad HOT/DRY, airflow permissive, hysteresis, min times, pulse, sump | DONE (core) | UI lacks DRY/min-temp/pulse/delay fields |
| 6. Decision order | DONE (core) | HOA outside software |
| 7. Heater with deadband and interlocks | DONE (core) | UI uses absolute temps not offsets |
| 7. Lights age-based program | PARTIAL | core: daily windows only; UI: one pair |
| 7. Buzzer from alarm engine; mute/ack; latch | PARTIAL | `alarms.c` DONE + tested, **not wired**; UI ack-all only |
| 8. Feed system rules and self-checks | PARTIAL | `feed.c` tested, not wired, no persistence; motors 2/3 unknown |
| 8. Power ATS states, interlock, staggered restart | PARTIAL | `power.c` tested, not wired; AMF question open; hardware interlock needed |
| 9. Alarm levels, delay, hysteresis, latch, ack, mute, dedupe | PARTIAL | module tested, not wired |
| 9. Email grouped/rate-limited | DONE (mock) | `code.gs` 65/65 on mock; real MailApp untested |
| 9. Offline trigger every minute | DONE (mock) | `watchdog()`; install trigger + quota check on real Google |
| 9. SMS path hook | MISSING | design only; add a UART/GSM `sms_out` module later |
| 10. Dashboard page content | PARTIAL | missing eth0/IP/GW/DHCP, reachability, per-fan commanded, feed/power details, board details |
| 10. Fan settings page | PARTIAL | missing hold/expiry, stage groups, stagger, min on/off |
| 10. Setpoints page | PARTIAL | missing pad DRY, delay, pulse, age-based lights, feed meals by age, power, limits |
| 10. Alarms / Logs / Board pages | PARTIAL | per-alarm ack/mute, paging, GPIO board details missing |
| 10. Roles viewer/operator/admin + device keys | PARTIAL | backend DONE; UI blocked by missing `role` |
| 10. Confirm dialogs generator/feed | DONE (UI) | uses `confirm()` |
| 10. Online/offline banners, command stages, controls locked while running, activity log | DONE (UI, mock only) | needs live backend |
| 10. Apps Script limits | DONE (design) | cell cap needs archive export (B-7) |
| 11. Hardware failsafe in PL | PARTIAL | RTL written, not simulated; unsafe contactor/placeholder issues (D-A1, A2, A9) |
| 11. Opto relays, flyback, mechanical thermostat, e-stop, enclosure | N/A (owner wiring) | include in commissioning guide |
| 11. Use PS watchdog | DONE (HAL) / PARTIAL | not called by integrated daemon |
| 11. I/O expansion recommendation | MISSING | needs connector pinout |
| 12. Local persistent log on eMMC (SQLite or CSV) | DONE (CSV) / UNTESTED (SQLite) | |
| 12. Cloud 1/min + events, monthly archive, store-and-forward | PARTIAL | agent + backend tested separately; archive limit (B-7) |
| 12. Tables (telemetry per-fan columns, commands, alarms, power, feed, config, health) | PARTIAL | per-fan columns missing (B-6) |
| 12. DS3231 + time sync + "clock invalid" safe defaults | PARTIAL | HAL RTC DONE; daemon uses stub |
| 13. Gemini setpoint suggestions | MISSING (last phase) | design export only |
| 14. Phase 0 discovery + pin map table | MISSING | never produced; see `17_INFO_NEEDED_FROM_OWNER.md` |
| 14. Simulator mode | DONE | `poultryd --sim` (stub HAL) |
| 14. RS485 Modbus reading | PARTIAL | HAL tested on pty; registers `TODO_USER` |
| 15. Updates through `update.sh` from GitHub | PARTIAL | 6.2 `update.sh` written (SHA-256 + rollback), untested on board |
| 15. Secrets out of GitHub, long random key | DONE (design) | backend keys random; conf files 0600 |
| Old project parity (Log/History/State tabs, details.html, read-back, `sys_led` issue) | MISSING | decide what to keep (B-11) |
| LAN controller `ETH_CTRL`, Modbus TCP | MISSING | documented only |
| UART HMI (hardware unknown) | PARTIAL | bridge + protocol tested vs mock |
| Vitis project (build in Vitis) | PARTIAL | instructions + Makefile; no `.prj` generated |
| Boot image (BOOT.BIN, image.ub) | MISSING | needs XSA + PetaLinux build |
| Long-run, power-fail, thermal tests | MISSING | |


## Fix 9 reassessment

The current authoritative statuses are in `../AUDIT_FIX9.md`. The following high-priority gaps remain: full contract settings-to-daemon mapping; browser-level end-to-end website validation; fresh complete HTTP and real-agent round-trip test completion; real Google deployment; actual HMI/target network validation; Modbus TCP (not implemented); exact XSA/pin/PS preset data; Vivado synthesis/bitstream/simulation; PetaLinux build/boot; ARM/BusyBox target verification; sensor/generator/failsafe physical validation; and SQLite-enabled target build. Do not treat historical mock results as current hardware proof.

---
## Fix 11 reassessment (2026-11-22)

The post-Fix 10 Setpoints rejection list is no longer accurate for the following fields: `flock_start_date`, `pad.temp_limit_c`, `humidity.rh_low_limit`, `humidity.pad_rh_block`, `heater.on_offset_c`, `heater.off_offset_c`, `feed.schedule[]`, `power.engine_stop_mode=amf`, `limits.safe_min_c` and `limits.safe_max_c`. These now have Contract-E parsing, native persistence/runtime mapping, reverse JSON and real-agent/daemon simulation coverage (62/62). `power.engine_stop_mode=board` remains deliberately blocked until GEN_STOP polarity and control sequence are confirmed.

Still open after Fix 11: the jsdom/browser suite (dependency unavailable), physical UART, ARM runtime, live Google deployment, Vivado/XSim/FPGA testbench, PetaLinux build/boot, hardware commissioning, and Modbus TCP (not implemented). Host SQLite-enabled storage tests passed 51/51; this does not prove the ARM target SQLite runtime. See `AUDIT_FIX11.md` and `docs/SETTINGS_MAPPING.md` for evidence and exact restrictions.

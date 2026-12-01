# CHANGES_FIX10 — Fix 10 remediation

Base: `POULTRY_AI_HANDOFF_FIX10_BASE.zip`; work limited to the live tree; historical folders/reports retained.

## P1 — settings contract adapter

- Added strict Contract-E -> daemon-v2 mapping in `daemon/storage/settings.c/.h` and documented every supported/blocked field in `docs/SETTINGS_MAPPING.md`.
- Agent forwards the original `base_version` and full supported document atomically. Apps Script no longer replaces the submitted base revision.
- Added current native-settings read-back from the daemon in cloud sync; Apps Script converts supported native values back to contract-E and stores actual board-applied settings.
- Agent persists and reports `applied_version`, `applied_at`, and daemon `clamped[]`.
- Real-agent tests cover 16 fans, age curve, light program, units, stale version, unsupported/unknown atomic refusal, clamp, result upload and read-back. P1 remains PARTLY because no real native mapping exists for the blocked fields listed in `SETTINGS_MAPPING.md`; full browser-to-code.gs-to-agent combined path was not run.

## P2 — HTTP source and stale assertions

- Corrected source enum assertions and added token-bound HMI/ETH tests plus source spoof rejection. HTTP suite 273/273.

## P3 — UART/HMI and LAN

- Updated HMI bridge payload handling and token file permissions; rewrote fixture/mock selftest around current canonical endpoints, 16 fans and command names.
- Added real-daemon simulator UART test. Results 55/55 mock and 51/51 real daemon sim.
- ETH_CTRL loopback 9/9. Modbus TCP remains not implemented and docs state so.

## P4 — recheck fixes

- HTTP `since` upper-bound comparison uses a wide unsigned type.
- Install checksum mismatch aborts unless explicit `POULTRYD_SKIP_SHA=1`; release tag validation hardened; authenticated curl reads a private 0600 header file rather than exposing tokens in argv.
- `clock_set_system()` rejects `time_t` narrowing with `-EOVERFLOW`; 32-bit compile/runtime not available here.
- Agent uses one static empty JSON object; `agent.conf.example` documents token pairing.
- LAN test avoids shadowing `http`; daemon/http Makefile wrapper points to the current live layout.
- Deploy test 5/5.

## P5 — failsafe source and block design

- Heartbeat recovery requires configurable multiple edges, max gap and stable window; hold reset value is configurable. Testbench covers timeout, glitch, recovery, e-stop, hold bits and masks, and now exits nonzero with `$fatal` on failure.
- Connected `estop_ok` and `alarm_force` BD ports and added unresolved XDC TODO constraints. No pin/polarity invented.
- No Icarus/Verilator/Vivado/xsim available; RTL simulation and synthesis NOT RUN.

## P7–P10

- Ported/adapted the jsdom test and package metadata; browser/jsdom suite not run (jsdom unavailable offline). Website static check 12/12.
- Reworked `daemon/tests/e2e/run.sh` to run all available host suites with per-suite timeouts.
- Kept `C_daemon/` archived/read-only.
- Updated README, FIX_PROGRESS, review matrix, missing features, settings mapping, commissioning guide, owner request list and this audit.

All exact test commands and evidence are in `AUDIT_FIX10.md`.

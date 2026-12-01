# Owner request list — facts needed before hardware commissioning


- **E-stop and failsafe outputs:** provide the schematic page and confirmed package/carrier pins, IO voltage standard and active polarity for `estop_ok` and `alarm_force`. Confirm the e-stop loop is normally closed and independently interrupts hazardous outputs. Confirm EB/GEN/GEN_START active polarity and whether HOLD_RESET_VALUE low is safe. Do not set these until an electrical engineer signs off.
Do not guess any of these values. Provide a document, board output or signed engineering decision for each item. These are blockers, not software defaults.

## Board and FPGA

1. Exact MYIR board model, PCB revision, carrier-board revision and serial/part identifiers.
2. MYIR board files and PS preset XML for this exact revision (DDR, MIO, clocks, reset and Ethernet configuration).
3. Generated Vivado XSA from the selected design, with tool version and SHA-256.
4. Full connector-to-FPGA pin map, bank voltage, I/O standard, output polarity and relay-driver schematic for every field output.
5. Confirm each AXI GPIO base address and IRQ/clock/reset from the XSA/device tree; provide generated names and register map. Do not use values copied from a different board.
6. Ethernet PHY model/address, reset GPIO, clocking and timing from the schematic/device tree.
7. QSPI/eMMC partition map and verified backup/rollback method.
8. Which non-console UART is physically wired to the HMI and which one is wired to the RS485 transceiver. Provide device tree aliases and electrical levels.

## Safety and process

9. Approved fail-safe output truth table: which fan relays must be ON, alarm/buzzer polarity, and exact HOLD behaviour for EB/GEN contactors and GEN_START.
10. Confirmation that the PL hold logic is safe across Linux process death, PS reset, PL reset, full board power loss and bitstream reconfiguration. Supply contactor auxiliary feedback/latching design.
11. Generator interface: AMF controller model, OEM wiring, whether engine stop is `amf` (default assumption) or board-controlled, and the approved stop/cooldown sequence if board-controlled.
12. Feed hardware: motor/auger chain, which motors exist (current assumption M1 and M4 only), limit switches, overload inputs, hopper sensors and emergency stop wiring.
13. Fan inventory: how many fans are installed, fan contactor ratings, rotation order, and approved grouping.
14. Pad/heater/pump inventory, sump float switch, mechanical thermostat and interlock details.
15. RS485 sensor make/model/datasheet: slave ID, baud, parity, function, register addresses, word order, scale, units and timeout.
16. Sensor inventory: actual number (1-4 supported in design intent), physical positions, calibration data and alarm thresholds.
17. Flock-day setpoint curves and breeder-guide reference: target temperature, RH limits, light hours and breed/strain; the five feeder motors are now manual-only.
18. Confirmation of manual hold permissions and override policy (software default: 4 hours; hold allowed only by operator/admin).

## Cloud and website

19. New Google Apps Script project and spreadsheet owner; deploy URL; approved execution/access settings; no credentials in this repository.
20. Who receives alerts, account type (consumer Gmail or Workspace), consent and approved daily mail quota.
21. GitHub repository and Pages deployment URL for the website; updater repository/source URL.
22. Approved API contract changes, if any, against `docs/02_CANONICAL_SHARED_CONTRACT.md`.

## Board discovery output

23. Paste the redacted output of every command listed in `docs/COMMISSIONING_GUIDE.md` section 1.
24. Run BusyBox `wget -S` against a controlled test endpoint and record 302/Location handling; confirm `--header` and `--post-file` support.
25. Confirm `/etc/poultry/agent.conf` owner and permissions are root:root, mode 0600 (do not share the secret content).
26. Confirm actual target architecture, libc, compiler, kernel and PetaLinux release; these determine whether static ARM build and SQLite are available.

## Defaults currently assumed (owner may change before commissioning)

- `TOOL_VERSION=2024.1` shared by Vivado/Vitis/PetaLinux.
- Fail-safe pattern: F01-F08 ON, ALARM_RELAY ON, BUZZER ON; PAD/HEATER/FEED OFF; EB/GEN contactors and GEN_START hold last output. This is an unverified design assumption.
- Output bus width is 32 bits; contract uses 27 signal positions. Physical pins/addresses remain TODO.
- Manual override default expiry 4 hours (14,400 seconds); hold flag permitted for operator/admin.
- Generator stop mode defaults to `amf`; in this mode `gen_stop` is rejected with `409 not_applicable_amf`.
- Feed motors M1 and M4 only; the chain is configurable for later expansion.
- Sensor interface intends 1-4 sensors, but the shipping default is one sensor until the owner supplies configuration.
- Spreadsheet timezone and visible time columns use Asia/Kolkata / IST (`dd-MM-yyyy hh:mm:ss a`).


Manual feeder revision: confirm the physical board path for relay_out[27], [28] and [29] (feeder lines 2–4), exact FPGA package balls, SOM pads, carrier-header pins, bank voltage and relay-driver polarity. Bits 21 and 22 reuse the previous FEED_M1 / FEED_M4 assignments but also require board verification.

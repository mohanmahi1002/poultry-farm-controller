# Manual feeder controller revision

## Requested operation

This revision replaces automatic feeding with exactly five independently controlled manual motor outputs:

1. Main feeder (`main_feeder`)
2. Feeder line 1 (`feed_line1`)
3. Feeder line 2 (`feed_line2`)
4. Feeder line 3 (`feed_line3`)
5. Feeder line 4 (`feed_line4`)

The operator visually checks the equipment and uses the dashboard ON/OFF control. No feeder sensor inputs are consumed. There is no feeder schedule, automatic sequencing, start/stop cycle, timed motor run, or automatic temperature/generator/hopper/pan/overload logic.

## Logical relay-bit allocation

| Output | Logical relay bit | Prior physical map in this project |
|---|---:|---|
| Main feeder | 21 | Existing `FEED_M1` assignment: SOM B28 / FPGA F20 (photo-inferred; verify) |
| Feeder line 1 | 22 | Existing `FEED_M4` assignment: SOM B29 / FPGA H16 (photo-inferred; verify) |
| Feeder line 2 | 27 | **Not assigned** |
| Feeder line 3 | 28 | **Not assigned** |
| Feeder line 4 | 29 | **Not assigned** |

Bits 23–26 remain assigned to generator start, generator stop, EB contactor and generator contactor. Bits 30–31 remain spare. The Vivado relay GPIO logical width is widened to 30 bits. The existing first two mappings are retained for minimal disruption.

**Do not invent or guess package pins for bits 27–29.** The supplied project does not establish the exact FPGA-ball, SOM-edge-pad and carrier-header path for those three outputs. These require the exact board revision schematic, continuity verification and I/O-bank voltage check before an XDC `PACKAGE_PIN` / `IOSTANDARD` can be added. The supplied B-edge pin table itself contains photo-inferred connections, and Bank 35 voltage was not verified. This ZIP is a source/configuration change, not a physically validated board release.

## Command/API

The canonical command is `set_feeder` with flat fields:

```json
{"cmd":"set_feeder","channel":"main_feeder","value":"ON"}
```

`channel` must be one of the five identifiers above; `value` must be exactly `ON` or `OFF`. The website presents five separate controls with confirmation prompts. The command is also validated in Apps Script and the LAN/HMI bridge.

The daemon exposes the current state as `feeders.enabled` and `feeders.items`, each item containing `id`, `name`, and `on`. The daemon retains the manual state in RAM until another manual command. All five start OFF on daemon start/restart and are forced OFF after an output-write failure or hardware failsafe. There is deliberately no persistence of ON state across restart.

## Sensor and schedule removal

The live simulation GPIO map no longer contains `hopper_high`, `hopper_low`, end-of-line pan or feeder overload inputs. The remaining digital input map covers EB sense, generator sense, sump float, emergency-stop loop and heater hardware OK. Any old `feed_schedule` field is accepted only as legacy settings round-trip data and is ignored by the active daemon. The old automatic `feed.c` module is retained in the repository as legacy reference code, not called by the active daemon.

## Files changed

- Vivado Tcl: relay output bus and AXI GPIO width now cover logical bits 0–29.
- `PIN_MAP.csv` and B-edge XDC comments: new feeder logical bits are listed; three physical assignments remain deliberately unmapped.
- Daemon: five-channel `CMD_SET_FEEDER` command queue, status and manual output writes.
- `io_map.json`: five output-only feeder channels with logical-bit metadata.
- Website: five separate manual ON/OFF controls; automatic feeder schedule/shortcut removed.
- Cloud Apps Script, cloud agent and LAN HMI: accept and forward `set_feeder` with channel and ON/OFF.
- Tests and documentation updated for the manual-only behavior.

## Before real hardware implementation

1. Obtain the exact SOM and carrier board schematic/revision.
2. Verify the physical route and available header pins for `relay_out[27]`, `[28]`, `[29]`.
3. Check FPGA I/O bank voltage and select a compatible I/O standard.
4. Check relay-driver input polarity, isolation, current and external protection.
5. Run Vivado DRC, synthesis and implementation; inspect all unconstrained ports and timing.
6. Commission with motors disconnected, then test through a properly rated and protected interface under qualified electrical supervision.

The feeder outputs are control signals only. They are not motor power outputs and must not drive motor windings directly.

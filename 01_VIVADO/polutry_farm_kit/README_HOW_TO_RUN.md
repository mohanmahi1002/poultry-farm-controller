# polutry_farm: Vivado 2024.1 kit (portable Windows layout)

## 0. Extract the complete project

1. Extract `POULTRY_FINAL_VIVADO_2024_1_MANUAL_FEEDERS_E_PROJECTS.zip` into `E:\projects`.
2. After extraction, the project root must be:

   `E:\projects\POULTRY_PROJECT_ORGANIZED`

3. Do **not** open the ZIP without extracting it. Do not copy only this kit folder out of the project. The other numbered folders contain the software, cloud, dashboard and test sources.

The active Vivado kit is here:

`E:\projects\POULTRY_PROJECT_ORGANIZED\01_VIVADO\polutry_farm_kit`

The Tcl build script detects its own folder automatically. It no longer expects `D:\poltry_form` or any other fixed drive path. You can move the extracted project later; the Tcl path remains relative to this kit folder.

## 1. Open Vivado

- Required tool version: **Vivado 2024.1**.
- From the project root, double-click `OPEN_VIVADO_2024_1.bat`.
- First run: the batch file starts Vivado and sources `01_VIVADO\polutry_farm_kit\build_polutry_farm.tcl`.
- The generated Vivado project is placed at:

  `E:\projects\POULTRY_PROJECT_ORGANIZED\01_VIVADO\polutry_farm_kit\polutry_farm\polutry_farm.xpr`

- Later runs: the batch file opens that existing `.xpr` project instead of creating it again.

If the batch file cannot locate Vivado, set the Windows environment variable `XILINX_VIVADO` or `VIVADO_HOME` to the Vivado 2024.1 installation folder, for example `C:\Xilinx\Vivado\2024.1`, or open Vivado manually and enter this in the Tcl Console:

```tcl
source {E:/projects/POULTRY_PROJECT_ORGANIZED/01_VIVADO/polutry_farm_kit/build_polutry_farm.tcl}
```

If you extracted the project to a different folder, change the sample path to match the actual location. The `.bat` file does this automatically based on its own location.

## 2. Board PS preset (required before a board-usable design)

The supplied ZIP does not contain the board-specific PS preset XML. Export it from the correct MYIR board project or obtain the matching preset from MYIR:

1. Open the known-working board project in the original Vivado version.
2. Open the block design and double-click the ZYNQ7 Processing System block.
3. Use **Presets** -> **Save Configuration...**.
4. Save the file as:

   `E:\projects\POULTRY_PROJECT_ORGANIZED\01_VIVADO\polutry_farm_kit\myir_ps_preset.xml`

Without this file, the Tcl script may create a reviewable block diagram using Vivado defaults, but DDR/MIO settings are not established for the MYIR board. Do not use that default-configured design on hardware.

## 3. Hardware-dependent settings (do not guess)

| Setting | What to provide | Default behavior |
|---|---|---|
| `BANK35_IOSTD` | `LVCMOS33`, `LVCMOS25` or `LVCMOS18`, selected only after measuring VCCO at SOM pad B1 (VDDIO_35_PL) | Empty; no B-edge XDC is added |
| `HOLD_RESET_VALUE` | Eight hex digits selected from the actual board relay/contact polarity | Empty; synthesis is skipped |
| `ADD_D_EDGE_XDC` | Keep `0` until every D-edge assignment is verified against the exact board revision | D-edge XDC is not added |
| `RUN_SYNTH` | Keep `0` until board preset, I/O voltage, every used pin, and relay polarity are confirmed | Synthesis is not run |

`HOLD_RESET_VALUE` only matters for bits in `HOLD_MASK = 0x06800000`: bit 23 GEN_START, bit 25 EB contactor, bit 26 GEN contactor. The safe de-energized level must come from the actual relay interface schematic; this kit does not guess it.

## 4. Manual feeder outputs in this revision

The five independent manual feeder outputs are:

| Dashboard motor | `relay_out` bit | Physical assignment status |
|---|---:|---|
| Main feeder | 21 | Former M1 mapping SOM B28 / FPGA F20; photo-inferred, verify |
| Feeder line 1 | 22 | Former M4 mapping SOM B29 / FPGA H16; photo-inferred, verify |
| Feeder line 2 | 27 | No verified physical mapping in supplied project |
| Feeder line 3 | 28 | No verified physical mapping in supplied project |
| Feeder line 4 | 29 | No verified physical mapping in supplied project |

All five are manual ON/OFF commands. No feeder sensor inputs, automatic schedule, or feeder sequencing are used. The FPGA failsafe forces all five feeder outputs OFF.

## 5. Pin files

- `PIN_MAP.csv`: logical signal -> SOM pin -> FPGA ball -> resistor reference and mapping confidence.
- `constraints/pins_B_edge.xdc`: existing photo-inferred B-edge assignments. The five logical feeder outputs use bits 21, 22, 27, 28 and 29; bits 27-29 have no physical package pin assignment in this kit.
- `constraints/pins_D_edge_UNVERIFIED.xdc`: optional and disabled by default. Do not enable until checked against the exact board schematic and revision.

The resistor references do not establish which pins of the carrier 2x25 header they reach. Verify continuity physically. Do not invent missing FPGA balls, SOM pads, or carrier-header numbers.

## 6. What the Tcl build does—and does not do

The script creates the Vivado project and block design, adds RTL and selected constraints, validates the block design, and creates the HDL wrapper. Its defaults do **not** run synthesis, implementation, bitstream generation, or board programming. Opening the generated `.xpr` is not evidence that the board pin map is correct.

## 7. Safety gate before hardware

Before synthesis/implementation or connecting relays/motors:

1. Confirm exact MYIR SOM and carrier-board model/revision.
2. Obtain matching schematic, PS preset XML, and verified FPGA-ball/SOM-pad/carrier-header map.
3. Measure Bank 35 voltage at SOM pad B1 relative to GND; do not assume 3.3 V.
4. Verify generator-start and contactor reset polarity, then determine `HOLD_RESET_VALUE` from the circuit.
5. Identify electrically safe physical routes for `relay_out[27]`, `[28]`, and `[29]`.
6. Confirm relay drivers, isolation, emergency-stop path and de-energized behavior with a qualified hardware engineer.

Relay GPIOs are logic-level control signals, not motor-power outputs. Keep motors, mains and generator contactors disconnected during software and FPGA bring-up. The supplied package has not been validated on the physical board.

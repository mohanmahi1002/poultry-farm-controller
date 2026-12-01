# 01_VIVADO: integrated Poultry Farm FPGA build

**Use the integrated kit in `polutry_farm_kit/` for this project revision.** It contains the Zynq block design Tcl, the 30-bit external relay bus, the 8-bit external digital-input bus, the failsafe RTL, and the B-edge / optional D-edge constraints.

> `fpga/vivado/build.tcl` is an older generic failsafe scaffold. It is not the integrated poultry-farm build entry point for this revision. Do not mix its XDC or project files with the `polutry_farm_kit` design.

## Current manual feeder allocation

The external logical output bus is `relay_out[29:0]`. AXI GPIO remains 32-bit; bits 30–31 are not exported and remain spare. The five manual feeder channels are:

| Motor | Relay bit | Current physical mapping |
|---|---:|---|
| Main feeder | 21 | Retained former M1 mapping: SOM B28 / FPGA F20 (photo-inferred; verify) |
| Feeder line 1 | 22 | Retained former M4 mapping: SOM B29 / FPGA H16 (photo-inferred; verify) |
| Feeder line 2 | 27 | No verified physical mapping yet |
| Feeder line 3 | 28 | No verified physical mapping yet |
| Feeder line 4 | 29 | No verified physical mapping yet |

The five outputs are manual ON/OFF controls only. There are no feeder sensor inputs or automatic feeder schedule/sequencing in the active daemon. The FPGA failsafe forces all five feeder output bits OFF.

## Layout

- `polutry_farm_kit/build_polutry_farm.tcl`: **integrated build entry point**.
- `polutry_farm_kit/src/poultry_failsafe.v`: active failsafe RTL source for the integrated kit.
- `polutry_farm_kit/constraints/pins_B_edge.xdc`: existing photo-inferred B-edge relay pin assignments. Three new relay bits (27–29) are intentionally not assigned to package pins.
- `polutry_farm_kit/constraints/pins_D_edge_UNVERIFIED.xdc`: optional and disabled by default; do not enable until verified against the exact board revision.
- `polutry_farm_kit/PIN_MAP.csv`: logical signals and the known / unknown physical pin information.
- `fpga/rtl/`: shared failsafe testbench and older reference copy of the same RTL. `fpga/vivado/` is not the active integrated project entry point.

## Before opening Vivado

1. Confirm the exact MYIR SOM and carrier-board model/revision.
2. Obtain the matching schematic, PS preset XML, and verified FPGA package-ball / SOM-pad / carrier-header map.
3. Measure the voltage between SOM pad B1 (VDDIO_35_PL) and GND. Do not assume 3.3 V.
4. Verify the reset polarity for generator-start and both contactors, and determine `HOLD_RESET_VALUE` from the actual interface.
5. Establish physical, electrically safe routes for `relay_out[27]`, `[28]`, and `[29]`. The supplied files do not identify those pins.

## Build setup for the requested Windows location

1. Extract the complete project ZIP into `E:\projects` (do not open it inside the compressed ZIP).
2. The project root will be `E:\projects\POULTRY_PROJECT_ORGANIZED`.
3. The integrated Vivado kit stays in `01_VIVADO\polutry_farm_kit`; do not copy only its contents to another folder.
4. Run `OPEN_VIVADO_2024_1.bat` from the project root. It locates the Tcl script relative to the batch file, so the project can be moved without changing Tcl paths.

The active build script is:

`E:\projects\POULTRY_PROJECT_ORGANIZED\01_VIVADO\polutry_farm_kit\build_polutry_farm.tcl`

Its `ROOT_DIR` is detected from `[info script]`; there is no hard-coded `D:/poltry_form` path. The generated project is stored under `01_VIVADO\polutry_farm_kit\polutry_farm\polutry_farm.xpr`.

Manual alternative in the Vivado Tcl Console:

```tcl
source {E:/projects/POULTRY_PROJECT_ORGANIZED/01_VIVADO/polutry_farm_kit/build_polutry_farm.tcl}
```

If the project is extracted somewhere else, use that actual path for the manual command. The batch launcher resolves it automatically. Vivado 2024.1 is required; set `XILINX_VIVADO` or `VIVADO_HOME` if Vivado is not discoverable automatically.

Before changing the SETTINGS block, read `polutry_farm_kit/README_HOW_TO_RUN.md`. In particular:

- `PS_PRESET_XML`: matching board-specific Zynq PS preset. The ZIP does not contain this board-specific XML; obtain/export it and save it in `polutry_farm_kit\myir_ps_preset.xml`.
- `BANK35_IOSTD`: one of `LVCMOS33`, `LVCMOS25`, or `LVCMOS18`, selected only after measuring the actual VCCO voltage.
- `HOLD_RESET_VALUE`: exactly eight hex digits selected from verified contactor/generator relay polarity.
- `ADD_D_EDGE_XDC`: leave `0` until every D-edge assignment is confirmed.
- `ONLY_USED_BITS`: keep `1` for this version (`relay_out[29:0]`, `din[7:0]`).
- `RUN_SYNTH`: leave `0` until the board preset, voltage, polarity and all used physical pin assignments are complete.

The first run creates the Vivado project and block design; later runs of the batch launcher open the generated `.xpr`. The defaults do not run synthesis, implementation, bitstream generation or board programming. Read all `FAILED`, `WARNING`, and `SUMMARY` lines in the Tcl Console. The supplied source package does not contain verified physical pin assignments for feeder bits 27–29, so it is **not ready for a complete hardware bitstream or motor connection**.

## Safety restrictions

- The supplied XDC includes photo-inferred B-edge assignments. Verify them against the exact hardware revision and with continuity testing.
- Bank 35 voltage is not established in the supplied project. `LVCMOS33` comments are placeholders, not confirmation.
- Do not invent FPGA balls or SOM/header pins for relay bits 27–29.
- Relay GPIOs are logic-level control signals, not motor power outputs. Use correctly rated, isolated drivers/contactors and independent e-stop / mechanical protection.
- Test with motors and mains disconnected until all pin, polarity, driver, and failsafe behavior has been reviewed by a qualified person.

# FPGA failsafe source handoff (Fix 9)

**Status: NOT BUILT / NOT SIMULATED.** This directory is a guarded Vivado source project, not a bitstream. No Vivado or HDL simulator was available in the build environment.

- The active block design instantiates `rtl/poultry_failsafe.v` as `failsafe_0`, places the 32-bit daemon output behind the failsafe, connects the heartbeat, exports `estop_ok` and `alarm_force`, and exports the failsafe-active indicator. Physical pin constraints remain `TODO_USER` and the build intentionally stops until they are filled from the exact board schematic. The old `failsafe_PLACEHOLDER.v` is retained only as historical material and is not selected.
- The active GPIO output bus is 32 bits. The fail-safe module uses the contract pattern: fan/alarm/buzzer force bits, PAD/HEATER/FEED safe-off bits, and hold mask for EB/GEN contactors and GEN_START.
- `TOOL_VERSION` is read from `code/3_DEVICE_board/toolchain.env` (currently 2024.1).
- The exact FPGA part, MYIR PS preset, package pins, I/O standards and peripheral routes must come from the exact board revision's schematic and board files. No part number or MIO mapping is assumed by this Fix 9 Tcl file.
- `pins.xdc` intentionally contains `TODO_USER` values. The Tcl build refuses to create a project until they are completed.
- A board-specific Tcl config must be made from `vivado/board-config.tcl.template`, verified by the owner/engineer, and passed using `MYIR_BOARD_CONFIG`. It must affirm the preset MIO mapping and the UART0/I2C0/watchdog routing. Do not mark a confirmation unless it is supported by the actual schematic/preset.

## Windows build steps

1. Install Vivado 2024.1 and use the license / board files for this exact MYIR target.
2. Obtain the correct part number, board preset XML and complete PL pin map from the exact board revision.
3. Fill `pins.xdc` using the schematic; replace every `TODO_USER` with verified values and matching I/O standards.
4. Copy `board-config.tcl.template` to a private `board-config.tcl`, then set only the owner-confirmed flags. Keep this file with the engineering evidence.
5. Open Vivado 2024.1 Tcl shell and set the verified environment values, one command per line:

```tcl
set ::env(MYIR_PART) "<verified-part-number>"
```

```tcl
set ::env(MYIR_PS_PRESET_XML) "C:/path/to/verified/preset.xml"
```

```tcl
set ::env(MYIR_BOARD_CONFIG) "C:/path/to/board-config.tcl"
```

```tcl
source vivado/build.tcl
```

The script is expected to stop with `BLOCKED-OWNER` while any source fact remains unresolved. `info complete` verifies Tcl structural completeness only; it does not replace a Vivado build.

## Failsafe limits

The PL watchdog/failsafe only proves its RTL behaviour after synthesis, timing analysis, programming and electrical tests. Holding the last commanded contactor output is not equivalent to measuring auxiliary-contact feedback; it may not survive full PL power loss or reconfiguration unless the external circuit provides a latch/hold path. An independent hardware interlock, emergency stop and mechanical ventilation protection are mandatory.

## Standalone failsafe testbench (Vivado 2024.1)

Run from the `task1_build_and_pins` directory in a Vivado 2024.1 command prompt. This compiles only the self-checking RTL testbench; it does not synthesize or certify the board design.

```bat
mkdir xsim_fix10
cd xsim_fix10
xvlog -sv ..\rtl\poultry_failsafe.v ..\rtl\poultry_failsafe_tb.v
xelab poultry_failsafe_tb -s poultry_failsafe_tb_sim
xsim poultry_failsafe_tb_sim -runall
```

Require the log line `ALL FAILSAFE TESTS PASS`; the testbench uses `$fatal` on a failure. This environment did not have Vivado, xsim, Icarus or Verilator, so this sequence is supplied for the owner and is **NOT RUN here**.

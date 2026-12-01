# Windows extraction and execution quick start

**Target extraction directory:** `E:\projects`

1. Save the project ZIP into `E:\projects`.
2. Right-click the ZIP -> **Extract All...** -> destination `E:\projects`.
3. Confirm this file exists: `E:\projects\POULTRY_PROJECT_ORGANIZED\OPEN_VIVADO_2024_1.bat`.
4. Double-click `OPEN_VIVADO_2024_1.bat`.
5. The first run creates the Vivado project under `01_VIVADO\polutry_farm_kit\polutry_farm\`. The next run opens the `.xpr` file.

The active Vivado Tcl build root is derived from the Tcl file's own location. No source code expects the former `D:\poltry_form` location. The package retains archived historical logs that can mention old build-machine paths; those are reference logs only and are not used by the active build.

## Manual Vivado alternative

In Vivado 2024.1 Tcl Console:

```tcl
source {E:/projects/POULTRY_PROJECT_ORGANIZED/01_VIVADO/polutry_farm_kit/build_polutry_farm.tcl}
```

## Required preconditions / limitations

- Vivado 2024.1 must be installed.
- Export/obtain the board-specific `myir_ps_preset.xml` and save it in `01_VIVADO\polutry_farm_kit\`.
- The default script creates a project and block design only. It does not run synthesis, implementation, bitstream generation or board programming.
- Do not enable synthesis or connect motors until carrier-board pin assignments, Bank 35 voltage and relay polarity are verified. Feeder bits 27-29 still have no verified physical package-pin assignments in the supplied project.

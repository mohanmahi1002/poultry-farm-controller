# Fix 9 W6 — FPGA/Vivado source

Files: `A_vivado_fpga/task1_build_and_pins/rtl/poultry_failsafe.v`, testbench, `vivado/build.tcl`, `pins.xdc`, `toolchain.env`.

Active design source references the 32-bit fail-safe source with force/hold masks and shared TOOL_VERSION 2024.2. Build has owner-data guards. Exact part, preset and pins remain TODO_USER.

Verification: Tcl structural completeness check PASS. No Vivado, Icarus, Verilator or xsim execution. No synthesis/bitstream/XSA. Hardware mapping is BLOCKED-OWNER.

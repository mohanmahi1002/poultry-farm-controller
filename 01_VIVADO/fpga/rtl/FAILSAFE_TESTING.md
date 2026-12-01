# Failsafe RTL test instructions

The testbench uses a **test-only** value for `HOLD_RESET_VALUE`; it is not a
statement about the real EB/GEN contactor polarity.

## Open-source simulator

From this folder, run:

```sh
./run_failsafe_tb.sh
```

The script uses Icarus Verilog when available, otherwise Verilator. It exits
with code 77 and prints `NOT RUN` when neither simulator is installed.

## Vivado XSim fallback

From this folder, run:

```sh
./run_xsim.sh
```

This executes the equivalent commands:

```sh
xvlog -sv poultry_failsafe.v poultry_failsafe_tb.v
xelab poultry_failsafe_tb -s poultry_failsafe_tb_sim
xsim poultry_failsafe_tb_sim -runall
```

## Production build block

The production RTL parameter `HOLD_RESET_VALUE` defaults to an X sentinel.
`vivado/build.tcl` refuses to create a project unless
`OWNER_CONFIRMED_HOLD_RESET_VALUE` is set to exactly eight hexadecimal digits
in the owner-provided board config. Do not replace the sentinel with zero or
any other value until the board schematic / relay interface polarity has been
confirmed. The bench test's `TEST_HOLD_RESET` value is only a simulation fixture.

The FPGA testbench still must be run on an actual simulator before this
hardware logic can be marked simulation-verified.

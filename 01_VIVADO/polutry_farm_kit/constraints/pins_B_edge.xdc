# POULTRY FARM - CONSERVATIVE B-EDGE XDC
# Vivado 2024.1
# Target part: xc7z020clg400-2
#
# IMPORTANT:
# - Active pin assignments below are the supplied/photo-inferred B-edge map.
#   Verify against the exact MYB-Y7Z010-C-POWERLINK V11 carrier schematic.
# - LVCMOS33 is a PLACEHOLDER. Confirm Bank 35 VCCO before implementation.
# - Do not use this file to program hardware until every used PL port has a
#   verified package pin and IOSTANDARD and all DRC errors are resolved.
# - relay_out[27], [28], [29] intentionally have no package-pin assignments.
# - D-edge candidates are intentionally commented out because their routing
#   on this exact carrier revision has not been verified.
# - Use suitable isolated/rated relay or motor drivers; never drive motors
#   directly from FPGA pins.
#
# B-EDGE RELAY OUTPUTS: photo-inferred assignments, verify physically.

set_property -dict {PACKAGE_PIN M19 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[0]}]   ;# SOM B2  IO_B35_LP7  R123
set_property -dict {PACKAGE_PIN M20 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[1]}]   ;# SOM B3  IO_B35_LN7  R124
set_property -dict {PACKAGE_PIN N15 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[2]}]   ;# SOM B4  IO_B35_LP21 R125
set_property -dict {PACKAGE_PIN N16 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[3]}]   ;# SOM B5  IO_B35_LN21 R126
set_property -dict {PACKAGE_PIN K17 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[4]}]   ;# SOM B7  IO_B35_LP12 R127
set_property -dict {PACKAGE_PIN K18 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[5]}]   ;# SOM B8  IO_B35_LN12 R128
set_property -dict {PACKAGE_PIN L19 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[6]}]   ;# SOM B9  IO_B35_LP9  R129
set_property -dict {PACKAGE_PIN L20 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[7]}]   ;# SOM B10 IO_B35_LN9  R130
set_property -dict {PACKAGE_PIN J20 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[8]}]   ;# SOM B12 IO_B35_LP17 R131
set_property -dict {PACKAGE_PIN H20 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[9]}]   ;# SOM B13 IO_B35_LN17 R132
set_property -dict {PACKAGE_PIN J18 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[10]}]  ;# SOM B14 IO_B35_LP14 R133
set_property -dict {PACKAGE_PIN H18 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[11]}]  ;# SOM B15 IO_B35_LN14 R134
set_property -dict {PACKAGE_PIN L14 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[12]}]  ;# SOM B17 IO_B35_LP22 R135
set_property -dict {PACKAGE_PIN L15 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[13]}]  ;# SOM B18 IO_B35_LN22 R136
set_property -dict {PACKAGE_PIN K16 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[14]}]  ;# SOM B19 IO_B35_LP24 R137
set_property -dict {PACKAGE_PIN J16 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[15]}]  ;# SOM B20 IO_B35_LN24 R138
set_property -dict {PACKAGE_PIN K19 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[16]}]  ;# SOM B22 IO_B35_LP10 R118
set_property -dict {PACKAGE_PIN J19 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[17]}]  ;# SOM B23 IO_B35_LN10 R139
set_property -dict {PACKAGE_PIN G19 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[18]}]  ;# SOM B24 IO_B35_LP18 R140
set_property -dict {PACKAGE_PIN G20 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[19]}]  ;# SOM B25 IO_B35_LN18 R141
set_property -dict {PACKAGE_PIN F19 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[20]}]  ;# SOM B27 IO_B35_LP15 R142
set_property -dict {PACKAGE_PIN F20 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[21]}]  ;# SOM B28 IO_B35_LN15 R143 - Main feeder logical bit
set_property -dict {PACKAGE_PIN H16 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[22]}]  ;# SOM B29 IO_B35_LP13 R144 - Feeder line 1 logical bit
set_property -dict {PACKAGE_PIN H17 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[23]}]  ;# SOM B30 IO_B35_LN13 R145
set_property -dict {PACKAGE_PIN G17 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[24]}]  ;# SOM B32 IO_B35_LP16 R146
set_property -dict {PACKAGE_PIN G18 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[25]}]  ;# SOM B33 IO_B35_LN16 R147
set_property -dict {PACKAGE_PIN H15 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[26]}]  ;# SOM B34 IO_B35_LP19 R148
set_property -dict {PACKAGE_PIN G15 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {alarm_force}]      ;# SOM B35 IO_B35_LN19 R149

# MANUAL FEEDER LOGICAL OUTPUTS
# relay_out[21] = Main feeder    (candidate B-edge mapping F20)
# relay_out[22] = Feeder line 1  (candidate B-edge mapping H16)
# relay_out[27] = Feeder line 2  (no verified package pin - intentionally unconstrained)
# relay_out[28] = Feeder line 3  (no verified package pin - intentionally unconstrained)
# relay_out[29] = Feeder line 4  (no verified package pin - intentionally unconstrained)
#
# TOP-LEVEL PORTS IN system_wrapper.v THAT ARE NOT CONSTRAINED HERE:
# din[7:0], estop_ok, override_o, rs485_de[0], rs485_re_n[0],
# rs485_rx, rs485_tx, uart0_rx, uart0_tx, IIC_0_0_scl_io, IIC_0_0_sda_io.
# Their physical package pins and I/O standards must be confirmed from the
# exact carrier schematic before adding constraints.
#
# D-EDGE CANDIDATES FROM THE EARLIER UNVERIFIED FILE - DO NOT ENABLE YET:
# set_property -dict {PACKAGE_PIN F16 IOSTANDARD LVCMOS33} [get_ports {din[0]}]
# set_property -dict {PACKAGE_PIN F17 IOSTANDARD LVCMOS33} [get_ports {din[1]}]
# set_property -dict {PACKAGE_PIN E18 IOSTANDARD LVCMOS33} [get_ports {din[2]}]
# set_property -dict {PACKAGE_PIN E19 IOSTANDARD LVCMOS33} [get_ports {din[3]}]
# set_property -dict {PACKAGE_PIN D19 IOSTANDARD LVCMOS33} [get_ports {din[4]}]
# set_property -dict {PACKAGE_PIN D20 IOSTANDARD LVCMOS33} [get_ports {din[5]}]
# set_property -dict {PACKAGE_PIN C20 IOSTANDARD LVCMOS33} [get_ports {din[6]}]
# set_property -dict {PACKAGE_PIN B20 IOSTANDARD LVCMOS33} [get_ports {din[7]}]
# set_property -dict {PACKAGE_PIN E17 IOSTANDARD LVCMOS33} [get_ports {estop_ok}]
# set_property -dict {PACKAGE_PIN D18 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {rs485_tx}]
# set_property -dict {PACKAGE_PIN B19 IOSTANDARD LVCMOS33} [get_ports {rs485_rx}]
# set_property -dict {PACKAGE_PIN A20 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {rs485_de[0]}]
# set_property -dict {PACKAGE_PIN K14 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {rs485_re_n[0]}]
# set_property -dict {PACKAGE_PIN J14 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {override_o}]
# set_property -dict {PACKAGE_PIN L16 IOSTANDARD LVCMOS33} [get_ports {IIC_0_0_scl_io}]
# set_property -dict {PACKAGE_PIN L17 IOSTANDARD LVCMOS33} [get_ports {IIC_0_0_sda_io}]

# No constraints are assigned to PS DDR/FIXED_IO ports here; those are
# handled by the Zynq Processing System configuration.






# D-EDGE PIN ASSIGNMENTS
# Package pins from MYC-YZ70XX PinMapTable V1.0
# IOSTANDARD is temporary and must be verified against Bank 35 VCCO.

set_property -dict {PACKAGE_PIN F16 IOSTANDARD LVCMOS33} [get_ports {din[0]}]
set_property -dict {PACKAGE_PIN F17 IOSTANDARD LVCMOS33} [get_ports {din[1]}]
set_property -dict {PACKAGE_PIN E18 IOSTANDARD LVCMOS33} [get_ports {din[2]}]
set_property -dict {PACKAGE_PIN E19 IOSTANDARD LVCMOS33} [get_ports {din[3]}]
set_property -dict {PACKAGE_PIN D19 IOSTANDARD LVCMOS33} [get_ports {din[4]}]
set_property -dict {PACKAGE_PIN D20 IOSTANDARD LVCMOS33} [get_ports {din[5]}]
set_property -dict {PACKAGE_PIN C20 IOSTANDARD LVCMOS33} [get_ports {din[6]}]
set_property -dict {PACKAGE_PIN B20 IOSTANDARD LVCMOS33} [get_ports {din[7]}]

set_property -dict {PACKAGE_PIN E17 IOSTANDARD LVCMOS33} [get_ports {estop_ok}]
set_property -dict {PACKAGE_PIN D18 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {rs485_tx}]
set_property -dict {PACKAGE_PIN B19 IOSTANDARD LVCMOS33} [get_ports {rs485_rx}]
set_property -dict {PACKAGE_PIN A20 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {rs485_de[0]}]
set_property -dict {PACKAGE_PIN K14 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {rs485_re_n[0]}]
set_property -dict {PACKAGE_PIN J14 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {override_o}]

set_property -dict {PACKAGE_PIN L16 IOSTANDARD LVCMOS33} [get_ports {IIC_0_0_scl_io}]
set_property -dict {PACKAGE_PIN L17 IOSTANDARD LVCMOS33} [get_ports {IIC_0_0_sda_io}]






# =========================================================
# POULTRY FARM - REMAINING PIN ASSIGNMENTS
# Source: MYC-YZ70XX PinMapTable V1.0
# Target: XC7Z020CLG400-2
# Requested I/O standard: LVCMOS33
# =========================================================

# ---------------------------------------------------------
# MANUAL FEEDER OUTPUTS - BANK 34
# ---------------------------------------------------------

# Feeder line 2
set_property -dict {PACKAGE_PIN T11 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[27]}]

# Feeder line 3
set_property -dict {PACKAGE_PIN T10 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[28]}]

# Feeder line 4
set_property -dict {PACKAGE_PIN T12 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[29]}]


# ---------------------------------------------------------
# UART0 SIGNALS - BANK 34
# ---------------------------------------------------------

# UART0 Receive
set_property -dict {PACKAGE_PIN V12 IOSTANDARD LVCMOS33} [get_ports {uart0_rx}]

# UART0 Transmit
set_property -dict {PACKAGE_PIN W13 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {uart0_tx}]


# =========================================================
# END OF REMAINING PIN ASSIGNMENTS
# =========================================================

# POULTRY FARM - REVISED B-EDGE XDC (Vivado 2024.1)
# Target part: xc7z020clg400-2
#
# Retains the supplied B-edge relay map for relay_out[0:26] and alarm_force.
# Five manual feeders: relay_out[21]=Main, [22]=Line1, [27]=Line2,
# [28]=Line3, [29]=Line4. Only [21] and [22] currently have a candidate
# physical assignment in the supplied pin map. [27:29] MUST remain unmapped
# until exact FPGA package balls are confirmed for MYB-Y7Z010-C-POWERLINK V11.
#
# IMPORTANT: B-edge pins are photo-inferred and LVCMOS33 is a placeholder.
# Confirm exact carrier revision, continuity, and Bank 35 VCCO before use.
# If Bank 35 is not 3.3 V, replace LVCMOS33 on every active line with the
# matching IOSTANDARD (e.g. LVCMOS25 or LVCMOS18) after measurement.
# This file reduces missing constraints for known B-edge ports; it does NOT
# make the design bitstream-ready while relay_out[27:29] or other ports remain
# physically unmapped. Do not bypass UCIO/NSTD DRCs to program hardware.
# Do not connect motors directly to FPGA pins; use rated isolated drivers.
#
# B-edge (B2..B35, series resistors R118,R123-R149): 27 relay outputs + alarm_force
# Generated from MYC-YZ70XX pin map (MYIR V1.0) / MYC-Y7Z020-V2 pin table. XC7Z020-CLG400.
# I/O standard = the voltage measured on SOM pad B1 (VDDIO_35_PL). LVCMOS33 below is only a placeholder:
# build_polutry_farm.tcl rewrites it from BANK35_IOSTD and adds NO constraints while BANK35_IOSTD is empty.
# Pin = ball from the MYIR pin map. Resistor names come from the board photos (by position): verify with a multimeter.
# No PULLTYPE is set: relay polarity (active high or low) is not confirmed, so a pull-down is not assumed safe.

set_property -dict {PACKAGE_PIN M19 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[0]}]   ;# SOM B2  IO_B35_LP7  R123
set_property -dict {PACKAGE_PIN M20 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[1]}]   ;# SOM B3  IO_B35_LN7  R124
set_property -dict {PACKAGE_PIN N15 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[2]}]   ;# SOM B4  IO_B35_LP21  R125
set_property -dict {PACKAGE_PIN N16 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[3]}]   ;# SOM B5  IO_B35_LN21  R126
set_property -dict {PACKAGE_PIN K17 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[4]}]   ;# SOM B7  IO_B35_LP12  R127
set_property -dict {PACKAGE_PIN K18 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[5]}]   ;# SOM B8  IO_B35_LN12  R128
set_property -dict {PACKAGE_PIN L19 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[6]}]   ;# SOM B9  IO_B35_LP9  R129
set_property -dict {PACKAGE_PIN L20 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[7]}]   ;# SOM B10  IO_B35_LN9  R130
set_property -dict {PACKAGE_PIN J20 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[8]}]   ;# SOM B12  IO_B35_LP17  R131
set_property -dict {PACKAGE_PIN H20 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[9]}]   ;# SOM B13  IO_B35_LN17  R132
set_property -dict {PACKAGE_PIN J18 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[10]}]   ;# SOM B14  IO_B35_LP14  R133
set_property -dict {PACKAGE_PIN H18 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[11]}]   ;# SOM B15  IO_B35_LN14  R134
set_property -dict {PACKAGE_PIN L14 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[12]}]   ;# SOM B17  IO_B35_LP22  R135
set_property -dict {PACKAGE_PIN L15 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[13]}]   ;# SOM B18  IO_B35_LN22  R136
set_property -dict {PACKAGE_PIN K16 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[14]}]   ;# SOM B19  IO_B35_LP24  R137
set_property -dict {PACKAGE_PIN J16 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[15]}]   ;# SOM B20  IO_B35_LN24  R138
set_property -dict {PACKAGE_PIN K19 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[16]}]   ;# SOM B22  IO_B35_LP10  R118
set_property -dict {PACKAGE_PIN J19 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[17]}]   ;# SOM B23  IO_B35_LN10  R139
set_property -dict {PACKAGE_PIN G19 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[18]}]   ;# SOM B24  IO_B35_LP18  R140
set_property -dict {PACKAGE_PIN G20 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[19]}]   ;# SOM B25  IO_B35_LN18  R141
set_property -dict {PACKAGE_PIN F19 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[20]}]   ;# SOM B27  IO_B35_LP15  R142
set_property -dict {PACKAGE_PIN F20 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[21]}]   ;# SOM B28  IO_B35_LN15  R143
set_property -dict {PACKAGE_PIN H16 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[22]}]   ;# SOM B29  IO_B35_LP13  R144
set_property -dict {PACKAGE_PIN H17 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[23]}]   ;# SOM B30  IO_B35_LN13  R145
set_property -dict {PACKAGE_PIN G17 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[24]}]   ;# SOM B32  IO_B35_LP16  R146
set_property -dict {PACKAGE_PIN G18 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[25]}]   ;# SOM B33  IO_B35_LN16  R147
set_property -dict {PACKAGE_PIN H15 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {relay_out[26]}]   ;# SOM B34  IO_B35_LP19  R148
set_property -dict {PACKAGE_PIN G15 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {alarm_force}]   ;# SOM B35  IO_B35_LN19  R149

# MANUAL FEEDER OUTPUTS (logical AXI GPIO bits)
# relay_out[21] = main_feeder (existing FEED_M1 physical mapping retained)
# relay_out[22] = feed_line1 (existing FEED_M4 physical mapping retained)
# relay_out[27] = feed_line2 — PHYSICAL PIN UNMAPPED: verify SOM/carrier schematic
# relay_out[28] = feed_line3 — PHYSICAL PIN UNMAPPED: verify SOM/carrier schematic
# relay_out[29] = feed_line4 — PHYSICAL PIN UNMAPPED: verify SOM/carrier schematic
# Do not add PACKAGE_PIN/IOSTANDARD for [27:29] until the exact FPGA ball, bank voltage
# and carrier wiring have been verified against the actual board revision.

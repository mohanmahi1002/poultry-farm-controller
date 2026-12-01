# D-edge Bank 35 candidates (D7..D25): inputs, RS485, e-stop, override, I2C
# Generated from MYC-YZ70XX pin map (MYIR V1.0) / MYC-Y7Z020-V2 pin table. XC7Z020-CLG400.
# UNVERIFIED: D-edge Bank 35 pins. Nothing proves these are free on your base board or where they go.
# Not used unless ADD_D_EDGE_XDC = 1 in build_polutry_farm.tcl. Check the base-board schematic first.
# I/O standard placeholder: same rule as pins_B_edge.xdc (rewritten from BANK35_IOSTD).
# I2C needs external pull-ups. uart0_tx / uart0_rx have NO pin here (all 16 D-edge Bank 35 pins are used).

set_property -dict {PACKAGE_PIN F16 IOSTANDARD LVCMOS33} [get_ports {din[0]}]   ;# SOM D7  IO_B35_LP6
set_property -dict {PACKAGE_PIN F17 IOSTANDARD LVCMOS33} [get_ports {din[1]}]   ;# SOM D8  IO_B35_LN6
set_property -dict {PACKAGE_PIN E18 IOSTANDARD LVCMOS33} [get_ports {din[2]}]   ;# SOM D9  IO_B35_LP5
set_property -dict {PACKAGE_PIN E19 IOSTANDARD LVCMOS33} [get_ports {din[3]}]   ;# SOM D10  IO_B35_LN5
set_property -dict {PACKAGE_PIN D19 IOSTANDARD LVCMOS33} [get_ports {din[4]}]   ;# SOM D12  IO_B35_LP4
set_property -dict {PACKAGE_PIN D20 IOSTANDARD LVCMOS33} [get_ports {din[5]}]   ;# SOM D13  IO_B35_LN4
set_property -dict {PACKAGE_PIN C20 IOSTANDARD LVCMOS33} [get_ports {din[6]}]   ;# SOM D14  IO_B35_LP1
set_property -dict {PACKAGE_PIN B20 IOSTANDARD LVCMOS33} [get_ports {din[7]}]   ;# SOM D15  IO_B35_LN1
set_property -dict {PACKAGE_PIN E17 IOSTANDARD LVCMOS33} [get_ports {estop_ok}]   ;# SOM D17  IO_B35_LP3
set_property -dict {PACKAGE_PIN D18 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {rs485_tx}]   ;# SOM D18  IO_B35_LN3
set_property -dict {PACKAGE_PIN B19 IOSTANDARD LVCMOS33} [get_ports {rs485_rx}]   ;# SOM D19  IO_B35_LP2
set_property -dict {PACKAGE_PIN A20 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {rs485_de}]   ;# SOM D20  IO_B35_LN2
set_property -dict {PACKAGE_PIN K14 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {rs485_re_n}]   ;# SOM D22  IO_B35_LP20
set_property -dict {PACKAGE_PIN J14 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {override_o}]   ;# SOM D23  IO_B35_LN20
set_property -dict {PACKAGE_PIN L16 IOSTANDARD LVCMOS33} [get_ports {IIC_0_0_scl_io}]   ;# SOM D24  IO_B35_LP11
set_property -dict {PACKAGE_PIN L17 IOSTANDARD LVCMOS33} [get_ports {IIC_0_0_sda_io}]   ;# SOM D25  IO_B35_LN11

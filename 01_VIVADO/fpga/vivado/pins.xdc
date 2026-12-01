# =============================================================================
# vivado/pins.xdc  --  ALL pin/IO-standard values are TODO_USER placeholders.
# =============================================================================
# build.tcl stops after synthesis while any non-comment line below contains TODO_USER.
#
# HOW TO FILL A LINE
#   1. Pick a free PL ball from the MYC-YZ70XX pin map (Bank 34 / Bank 35 columns "Ball").
#      Bank 34 and 35 are HR banks: their VCCO is supplied by YOUR baseboard
#      (VDDIO_34_PL / VDDIO_35_PL), so IOSTANDARD must match that voltage
#      (3.3 V -> LVCMOS33, 2.5 V -> LVCMOS25, 1.8 V -> LVCMOS18).
#   2. Replace BOTH TODO_USER words on the line, e.g. (EXAMPLE ONLY, ball V15 = IO_B34_LP10):
#        set_property -dict {PACKAGE_PIN V15 IOSTANDARD LVCMOS33} [get_ports {relay_out[0]}]
#   3. Do not reuse a ball already wired to something on your baseboard (PL Ethernet x2,
#      LEDs, GPIO header, RS232/RS485/CAN transceivers). Check the MYB-Y7Z010/20 schematic.
#   4. Optional per-pin extras: DRIVE 8, SLEW SLOW, PULLTYPE PULLDOWN (recommended on relay
#      outputs so they float low at power-up/configuration).
#   5. Ports are named after the block-design external ports / wrapper ports; do not rename.
# Pins not in this file: DDR, MIO (fixed by the PS), JTAG, FPGA_CONFIG_*.
# =============================================================================


# ---- 32-bit output map. 27 signals used, 5 spare. Pin values are intentionally unresolved.
# Bit 0..15 F01..F16; 16 alarm relay; 17 buzzer; 18 pad; 19 heater; 20 light;
# 21/22 feed M1/M4; 23 GEN_START; 24 GEN_STOP; 25 EB contactor; 26 GEN contactor; 27..31 spare.
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[0]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[1]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[2]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[3]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[4]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[5]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[6]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[7]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[8]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[9]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[10]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[11]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[12]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[13]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[14]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[15]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[16]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[17]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[18]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[19]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[20]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[21]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[22]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[23]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[24]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[25]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[26]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[27]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[28]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[29]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[30]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {relay_out[31]}]
# ---- 16 digital inputs (din) - TODO_USER: map to contract signal list
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {din[0]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {din[1]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {din[2]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {din[3]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {din[4]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {din[5]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {din[6]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {din[7]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {din[8]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {din[9]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {din[10]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {din[11]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {din[12]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {din[13]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {din[14]}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {din[15]}]

# ---- RS485 (AXI UART 16550) - TODO_USER: de and re_n carry the same level
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {rs485_tx}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {rs485_rx}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {rs485_de}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {rs485_re_n}]

# ---- Failsafe override indicator - TODO_USER: 1 = override active
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {override_o}]

# ---- PS UART0 via EMIO - TODO_USER
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {uart0_tx}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {uart0_rx}]

# ---- PS I2C0 via EMIO (DS3231 RTC) - TODO_USER: open-drain, external pull-ups required (usually on baseboard)
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {IIC_0_scl_io}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {IIC_0_sda_io}]

# I2C lines: add PULLUP true only if the baseboard has no external pull-ups, e.g.
#   set_property PULLTYPE PULLUP [get_ports {IIC_0_scl_io}]

# ---- Safety loop and independent fail-safe alarm indication (owner mapping required) ----
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {estop_ok}]
set_property -dict {PACKAGE_PIN TODO_USER IOSTANDARD TODO_USER} [get_ports {alarm_force}]

# Manual feeder output allocation (AXI GPIO logical bits)
# relay_out[21] = main_feeder; relay_out[22] = feed_line1
# relay_out[27] = feed_line2; relay_out[28] = feed_line3; relay_out[29] = feed_line4
# Physical package pin assignments are intentionally omitted until verified from the
# exact SOM/carrier schematic and FPGA bank voltage. Do not generate a board bitstream yet.

# =============================================================================
# vivado/build.tcl  --  MYIR MYC-Y7Z010/20-V2 failsafe controller
# Tool version is read from ../../toolchain.env; board part and PS preset are owner-supplied
#
# Run from the repo root (see README.md):
#   vivado -mode batch -source vivado/build.tcl -tclargs [synth_only] [force_todo]
#
# NOT TESTED AGAINST A REAL VIVADO RUN. Any "CONFIG.*" name that your Vivado
# rejects is collected and reported at the end (the script then stops).
# =============================================================================

set script_dir [file normalize [file dirname [info script]]]
set root_dir   [file normalize [file join $script_dir ..]]

# ----------------------------- USER CONFIGURATION ----------------------------
set board_root   [file normalize [file join $root_dir .. ..]]
set toolchain_file [file join $board_root toolchain.env]
if {![file exists $toolchain_file]} { error "Missing shared toolchain.env: $toolchain_file" }
set TOOL_VERSION ""
set tfh [open $toolchain_file r]
foreach line [split [read $tfh] "\n"] {
    if {[regexp {^\s*TOOL_VERSION=([0-9.]+)\s*$} $line -> v]} { set TOOL_VERSION $v }
}
close $tfh
if {$TOOL_VERSION eq ""} { error "TOOL_VERSION missing from $toolchain_file" }
set PART         TODO_USER
set PROJ_NAME    failsafe_ctrl
set BD_NAME      system
set PROJ_DIR     [file join $root_dir build $PROJ_NAME]
set OUT_DIR      [file join $root_dir build out]
set JOBS         4

# The board preset and exact part are hardware facts: do not guess them.
# Supply PS_PRESET_XML and PART after confirming the exact MYIR module/baseboard.
set PS_PRESET_XML ""
set BOARD_CONFIG ""
set FAILSAFE_SRC [file join $root_dir rtl poultry_failsafe.v]
set FAILSAFE_MODULE poultry_failsafe

# Resolve board values from environment only after owner verification.
if {[info exists ::env(MYIR_PART)]} { set PART $::env(MYIR_PART) }
if {[info exists ::env(MYIR_PS_PRESET_XML)]} { set PS_PRESET_XML $::env(MYIR_PS_PRESET_XML) }
if {[info exists ::env(MYIR_BOARD_CONFIG)]} { set BOARD_CONFIG $::env(MYIR_BOARD_CONFIG) }

if {[version -short] ne $TOOL_VERSION} {
    error "This project requires Vivado/Vitis/PetaLinux $TOOL_VERSION; running [version -short]. Change toolchain.env only after a coordinated retest."
}
if {$PART eq "TODO_USER" || $PS_PRESET_XML eq "" || ![file exists $PS_PRESET_XML]} {
    error "BLOCKED-OWNER: set verified MYIR_PART and MYIR_PS_PRESET_XML (board preset) before creating a project."
}
if {$BOARD_CONFIG eq "" || ![file exists $BOARD_CONFIG]} {
    error "BLOCKED-OWNER: provide MYIR_BOARD_CONFIG copied from board-config.tcl.template and filled from the exact board schematic/preset."
}
source [file normalize $BOARD_CONFIG]
foreach flag {OWNER_CONFIRMED_PRESET_MIO OWNER_CONFIRMED_UART0_EMIO OWNER_CONFIRMED_I2C0_EMIO OWNER_CONFIRMED_WDT} {
    if {![info exists $flag] || [set $flag] ne "1"} {
        error "BLOCKED-OWNER: $flag must be set to 1 only after the owner verifies it from the board schematic / preset."
    }
}
if {![info exists OWNER_CONFIRMED_HOLD_RESET_VALUE] || ![regexp {^[0-9A-Fa-f]{8}$} $OWNER_CONFIRMED_HOLD_RESET_VALUE]} {
    error "BLOCKED-OWNER: set OWNER_CONFIRMED_HOLD_RESET_VALUE to exactly 8 hex digits in MYIR_BOARD_CONFIG after confirming EB/GEN polarity from the schematic."
}
set FAILSAFE_HOLD_RESET_VALUE "32'h$OWNER_CONFIRMED_HOLD_RESET_VALUE"
if {![file exists $FAILSAFE_SRC]} { error "Failsafe source not found: $FAILSAFE_SRC" }
if {[file tail $FAILSAFE_SRC] ne "poultry_failsafe.v"} {
    error "Refusing a placeholder or alternate failsafe source: $FAILSAFE_SRC"
}
set fs_fh [open $FAILSAFE_SRC r]
set fs_text [read $fs_fh]
close $fs_fh
if {[regexp -nocase {placeholder|TODO_USER|TODO_FROM_XSA} $fs_text]} {
    error "Selected failsafe RTL contains a placeholder or unresolved owner value: $FAILSAFE_SRC"
}
set xdc_file [file join $script_dir pins.xdc]
set xdc_fh [open $xdc_file r]
set unresolved {}
foreach line [split [read $xdc_fh] "\n"] {
    set t [string trim $line]
    if {$t ne "" && [string index $t 0] ne "#" && [regexp {TODO_(USER|FROM_XSA)} $t]} { lappend unresolved $t }
}
close $xdc_fh
if {[llength $unresolved]} { error "BLOCKED-OWNER: pins.xdc still has unresolved pin/IO standards ([llength $unresolved] active lines). Fill using the MYIR schematic; build stopped before project creation." }
file mkdir $OUT_DIR

# ------------------------------- project -------------------------------------
create_project $PROJ_NAME $PROJ_DIR -part $PART -force
set_property target_language Verilog [current_project]
add_files -norecurse $FAILSAFE_SRC
add_files -fileset constrs_1 -norecurse [file join $script_dir pins.xdc]
# pins.xdc holds TODO_USER placeholders; keep it out of synthesis
set_property used_in_synthesis false [get_files pins.xdc]
update_compile_order -fileset sources_1

# ----------------------------- block design ----------------------------------
create_bd_design $BD_NAME

set ps processing_system7_0
create_bd_cell -type ip -vlnv xilinx.com:ip:processing_system7 $ps
apply_bd_automation -rule xilinx.com:bd_rule:processing_system7 \
    -config {make_external "FIXED_IO, DDR" apply_board_preset "0" Master "Disable" Slave "Disable"} \
    [get_bd_cells $ps]

set cfg_fail {}
proc ps_set {cell key val} {
    global cfg_fail
    if {[catch {set_property CONFIG.$key $val [get_bd_cells $cell]} err]} {
        lappend cfg_fail "$key = $val  ($err)"
    }
}

# --- board preset hook ---
# The verified board preset is the only source for DDR, MIO, QSPI, SD, GEM,
# reset and bank-voltage settings. Do not override those values with guesses.
ps_set $ps PCW_IMPORT_BOARD_PRESET [file normalize $PS_PRESET_XML]

# Generic PL-side interconnect requirements; these do not assign physical pins.
ps_set $ps PCW_USE_M_AXI_GP0            1
ps_set $ps PCW_EN_CLK0_PORT             1
ps_set $ps PCW_EN_RST0_PORT             1
ps_set $ps PCW_FPGA0_PERIPHERAL_FREQMHZ 100
ps_set $ps PCW_USE_FABRIC_INTERRUPT     1
ps_set $ps PCW_IRQ_F2P_INTR             1

# These routes must be explicitly checked against the board design before use.
if {$OWNER_CONFIRMED_UART0_EMIO eq "1"} {
    ps_set $ps PCW_UART0_PERIPHERAL_ENABLE 1
    ps_set $ps PCW_UART0_UART0_IO {EMIO}
}
if {$OWNER_CONFIRMED_I2C0_EMIO eq "1"} {
    ps_set $ps PCW_I2C0_PERIPHERAL_ENABLE 1
    ps_set $ps PCW_I2C0_I2C0_IO {EMIO}
}
if {$OWNER_CONFIRMED_WDT eq "1"} {
    ps_set $ps PCW_WDT_PERIPHERAL_ENABLE 1
    ps_set $ps PCW_WDT_PERIPHERAL_CLKSRC {CPU_1X}
}

if {[llength $cfg_fail]} {
    puts "ERROR: these PS7 settings were rejected by Vivado $TOOL_VERSION:"
    foreach f $cfg_fail { puts "   $f" }
    error "PS7 configuration failed (see list above)"
}

# ---- constant helpers ----
proc const_cell {name val} {
    create_bd_cell -type ip -vlnv xilinx.com:ip:xlconstant $name
    set_property -dict [list CONFIG.CONST_WIDTH 1 CONFIG.CONST_VAL $val] [get_bd_cells $name]
    return $name
}
const_cell one  1
const_cell zero 0

# ---- EMIO exposure: I2C0 interface, UART0 TX/RX ----
set iic [get_bd_intf_pins -quiet $ps/IIC_0]
if {[llength $iic] == 0} { error "PS7 has no IIC_0 interface (EMIO I2C0 not enabled?)" }
make_bd_intf_pins_external $iic

foreach {sig dir} {TX O RX I} {
    set p [get_bd_pins -quiet $ps/UART0_$sig]
    if {[llength $p] == 0} { error "PS7 pin UART0_$sig not found (EMIO UART0 not enabled?)" }
    create_bd_port -dir $dir uart0_[string tolower $sig]
    connect_bd_net $p [get_bd_ports uart0_[string tolower $sig]]
}
# tie remaining EMIO UART0 modem inputs inactive (active low -> 1)
foreach sig {CTSN DSRN DCDN RIN} {
    set p [get_bd_pins -quiet $ps/UART0_$sig]
    if {[llength $p]} { connect_bd_net $p [get_bd_pins one/dout] }
}

# ---- AXI GPIO blocks ----
create_bd_cell -type ip -vlnv xilinx.com:ip:axi_gpio axi_gpio_out   ;# contract: 32-bit output map
set_property -dict [list CONFIG.C_GPIO_WIDTH 32 CONFIG.C_ALL_OUTPUTS 1 \
    CONFIG.C_DOUT_DEFAULT 0x00000000] [get_bd_cells axi_gpio_out]

create_bd_cell -type ip -vlnv xilinx.com:ip:axi_gpio axi_gpio_in    ;# 16 inputs
set_property -dict [list CONFIG.C_GPIO_WIDTH 16 CONFIG.C_ALL_INPUTS 1] [get_bd_cells axi_gpio_in]

# heartbeat out (ch1, 1 bit) + override status in (ch2, 1 bit)
create_bd_cell -type ip -vlnv xilinx.com:ip:axi_gpio axi_gpio_hb
set_property -dict [list CONFIG.C_GPIO_WIDTH 1 CONFIG.C_ALL_OUTPUTS 1 \
    CONFIG.C_IS_DUAL 1 CONFIG.C_GPIO2_WIDTH 1 CONFIG.C_ALL_INPUTS_2 1] [get_bd_cells axi_gpio_hb]

# ---- RS485: AXI UART 16550, RTS -> DE (and /RE) ----
create_bd_cell -type ip -vlnv xilinx.com:ip:axi_uart16550 uart_rs485
foreach sig {ctsn dsrn dcdn rin} {
    set p [get_bd_pins -quiet uart_rs485/$sig]
    if {[llength $p]} { connect_bd_net $p [get_bd_pins one/dout] }
}
set p [get_bd_pins -quiet uart_rs485/freeze]
if {[llength $p]} { connect_bd_net $p [get_bd_pins zero/dout] }

create_bd_cell -type ip -vlnv xilinx.com:ip:util_vector_logic de_inv
set_property -dict [list CONFIG.C_SIZE 1 CONFIG.C_OPERATION not] [get_bd_cells de_inv]
connect_bd_net [get_bd_pins uart_rs485/rtsn] [get_bd_pins de_inv/Op1]

create_bd_port -dir O rs485_tx
create_bd_port -dir I rs485_rx
create_bd_port -dir O rs485_de
create_bd_port -dir O rs485_re_n
connect_bd_net [get_bd_pins uart_rs485/sout] [get_bd_ports rs485_tx]
connect_bd_net [get_bd_ports rs485_rx] [get_bd_pins uart_rs485/sin]
connect_bd_net [get_bd_pins de_inv/Res] [get_bd_ports rs485_de] [get_bd_ports rs485_re_n]

# UART IRQ -> PS IRQ_F2P
create_bd_cell -type ip -vlnv xilinx.com:ip:xlconcat irq_concat
set_property CONFIG.NUM_PORTS 1 [get_bd_cells irq_concat]
connect_bd_net [get_bd_pins uart_rs485/ip2intc_irpt] [get_bd_pins irq_concat/In0]
connect_bd_net [get_bd_pins irq_concat/dout] [get_bd_pins $ps/IRQ_F2P]

# ---- AXI interconnect / clocks / resets via automation ----
set first 1
foreach {cell} {axi_gpio_out axi_gpio_in axi_gpio_hb uart_rs485} {
    if {$first} {
        set ic {New AXI Interconnect}
        set first 0
    } else {
        set ic [get_bd_cells -filter {VLNV =~ "*axi_interconnect*"}]
        set ic "/[get_property NAME $ic]"
    }
    apply_bd_automation -rule xilinx.com:bd_rule:axi4 \
        -config [list Clk_master {Auto} Clk_slave {Auto} Clk_xbar {Auto} \
                      Master "/$ps/M_AXI_GP0" Slave "/$cell/S_AXI" \
                      intc_ip $ic master_apm {0}] \
        [get_bd_intf_pins $cell/S_AXI]
}
set rst [lindex [get_bd_cells -filter {VLNV =~ "*proc_sys_reset*"}] 0]
set rst_n [get_bd_pins $rst/peripheral_aresetn]
set clk   [get_bd_pins $ps/FCLK_CLK0]

# ---- failsafe module reference: logic forces only the contracted safe mask ----
update_compile_order -fileset sources_1
create_bd_cell -type module -reference $FAILSAFE_MODULE failsafe_0
if {[catch {set_property CONFIG.HOLD_RESET_VALUE $FAILSAFE_HOLD_RESET_VALUE [get_bd_cells failsafe_0]} fsparam_err]} {
    error "Cannot set failsafe HOLD_RESET_VALUE to owner-confirmed value $FAILSAFE_HOLD_RESET_VALUE: $fsparam_err"
}
if {[get_property CONFIG.HOLD_RESET_VALUE [get_bd_cells failsafe_0]] eq ""} {
    error "Vivado did not retain the owner-confirmed failsafe HOLD_RESET_VALUE"
}
connect_bd_net $clk   [get_bd_pins failsafe_0/clk]
connect_bd_net $rst_n [get_bd_pins failsafe_0/rstn]
connect_bd_net [get_bd_pins axi_gpio_hb/gpio_io_o] [get_bd_pins failsafe_0/heartbeat_in]
connect_bd_net [get_bd_pins axi_gpio_out/gpio_io_o] [get_bd_pins failsafe_0/relay_in]
create_bd_port -dir O -from 31 -to 0 relay_out
connect_bd_net [get_bd_pins failsafe_0/relay_out] [get_bd_ports relay_out]
# E-stop is a physical, normally-closed safety-loop input. The logical port is
# exposed here; its package pin, electrical standard and active polarity are
# deliberately TODO_USER in pins.xdc and must be verified from the schematic.
create_bd_port -dir I estop_ok
connect_bd_net [get_bd_ports estop_ok] [get_bd_pins failsafe_0/estop_ok]
# Export the independent fail-safe alarm indication for the owner-verified
# alarm driver path. relay_out also forces the contracted alarm relay/buzzer.
create_bd_port -dir O alarm_force
connect_bd_net [get_bd_pins failsafe_0/alarm_force] [get_bd_ports alarm_force]
set fs_active [get_bd_pins failsafe_0/failsafe_active]
connect_bd_net $fs_active [get_bd_pins axi_gpio_hb/gpio2_io_i]
create_bd_port -dir O override_o
connect_bd_net $fs_active [get_bd_ports override_o]

# ---- 16 digital inputs ----
create_bd_port -dir I -from 15 -to 0 din
connect_bd_net [get_bd_ports din] [get_bd_pins axi_gpio_in/gpio_io_i]

# ---- address editor (explicit assignments) ----
set dspace [get_bd_addr_spaces $ps/Data]
# Let Vivado allocate addresses. Exported XSA/address map is the source of truth.
# PetaLinux device-tree values remain TODO_FROM_XSA until this design is built.
assign_bd_address -target_address_space $dspace -force

regenerate_bd_layout
validate_bd_design
save_bd_design

# dump the resulting address map
if {![catch {set fh [open [file join $OUT_DIR axi_address_map.csv] w]}]} {
    puts $fh "segment,offset,range"
    foreach seg [get_bd_addr_segs -of_objects $dspace] {
        puts $fh "[get_property NAME $seg],[get_property OFFSET $seg],[get_property RANGE $seg]"
    }
    close $fh
}

# ---- wrapper ----
set bd_file [get_files ${BD_NAME}.bd]
generate_target all $bd_file
make_wrapper -files $bd_file -top
set wrap [lindex [glob -nocomplain [file join $PROJ_DIR * sources_1 bd $BD_NAME hdl ${BD_NAME}_wrapper.v]] 0]
if {$wrap eq ""} { error "BD wrapper not found under $PROJ_DIR" }
add_files -norecurse $wrap
set_property top ${BD_NAME}_wrapper [current_fileset]
update_compile_order -fileset sources_1

# ---- synthesis ----
launch_runs synth_1 -jobs $JOBS
wait_on_run synth_1
if {[get_property PROGRESS [get_runs synth_1]] ne "100%"} { error "Synthesis failed" }

# ---- implementation, bitstream, XSA ----
launch_runs impl_1 -to_step write_bitstream -jobs $JOBS
wait_on_run impl_1
if {[get_property PROGRESS [get_runs impl_1]] ne "100%"} { error "Implementation/bitstream failed" }

set xsa [file join $OUT_DIR ${PROJ_NAME}.xsa]
write_hw_platform -fixed -include_bit -force -file $xsa
puts "XSA written: $xsa"
close_project

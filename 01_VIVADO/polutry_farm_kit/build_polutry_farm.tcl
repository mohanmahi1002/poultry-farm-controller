# =============================================================================
# build_polutry_farm.tcl      Vivado 2024.1
#
# Creates project polutry_farm under this kit folder and builds the
# block design: PS7 + 3 AXI GPIO + RS485 UART16550 + failsafe RTL,
# validates it, creates the wrapper and adds the pin constraints (XDC).
#
# PORTABLE FOLDER LAYOUT (the ZIP can be extracted to E:\projects):
#   this file                      01_VIVADO/polutry_farm_kit/build_polutry_farm.tcl
#   src/poultry_failsafe.v         failsafe RTL source
#   constraints/*.xdc              physical pin constraints (D-edge is optional)
#   ../board/myir_ps_preset.xml     MYIR PS7 IP-XACT preset (XML; .xml.xml also detected)
#
# ROOT_DIR is detected from [info script], so this build does not depend on
# a fixed drive letter or a hard-coded folder. The generated project is kept
# beside this Tcl file in the polutry_farm/ subfolder.
#
# HOW TO RUN:
#   Preferred: extract the ZIP to E:\projects and run OPEN_VIVADO_2024_1.bat.
#   Manual Vivado Tcl Console command:
#     source {E:/projects/POULTRY_PROJECT_ORGANIZED/01_VIVADO/polutry_farm_kit/build_polutry_farm.tcl}
#
# NOT TESTED IN VIVADO (only Tcl syntax and logic were smoke-tested with stubs).
# Read the Tcl Console afterwards: every line starting with FAILED needs a look.
# The script keeps going after a failed step and lists them all in the SUMMARY.
#
# SAFETY:
#   * Implementation and bitstream are never run by this script.
#   * HOLD_RESET_VALUE (contactor polarity) is NOT guessed. Empty = no synthesis.
#   * BANK35_IOSTD (voltage of PL bank 35) is NOT guessed. Empty = no XDC is added.
#   * Existing generated project is backed up with a timestamp before rebuilding.
# =============================================================================

# ------------------------------ SETTINGS -------------------------------------
set PROJ_NAME         "polutry_farm"
# Resolve the kit directory from this Tcl file; works when extracted to E:\projects
# or another drive/folder and also handles spaces in the Windows path.
set ROOT_DIR          [file normalize [file dirname [info script]]]
set SRC_DIR           "$ROOT_DIR/src"
set XDC_DIR           "$ROOT_DIR/constraints"
set PART              "xc7z020clg400-2"   ;# MYC-Y7Z020 = XC7Z020-2CLG400I. Same part string as your 2023.2 project.
# The preset is stored in 01_VIVADO/board, one level above this kit.
# Also accept the accidental double extension produced by Windows file renaming.
set PS_PRESET_XML     ""
foreach candidate [list \
    "$ROOT_DIR/../board/myir_ps_preset.xml" \
    "$ROOT_DIR/../board/myir_ps_preset.xml.xml" \
    "$ROOT_DIR/myir_ps_preset.xml" \
    "$ROOT_DIR/myir_ps_preset.xml.xml"] {
    if {[file exists $candidate]} {
        set PS_PRESET_XML [file normalize $candidate]
        break
    }
}
set BD_NAME           "system"
set HOLD_RESET_VALUE  ""      ;# exactly 8 hex digits. Empty = not set (synthesis is skipped).
set BANK35_IOSTD      ""      ;# LVCMOS33 / LVCMOS25 / LVCMOS18 = what you MEASURE on SOM pad B1. Empty = XDC not added.
set ADD_D_EDGE_XDC    0       ;# 1 = also add the UNVERIFIED D-edge constraints
set ONLY_USED_BITS    1       ;# 1 = export relay_out[29:0] and din[7:0] only (contract uses these); 0 = full 32 / 16 bits
set ENABLE_UART0_EMIO 1
set ENABLE_I2C0_EMIO  1
set ENABLE_WDT        1
set NO_BLOCK_MODULES  {}      ;# module names that must NOT be placed as a block (helper sub-modules)
set RUN_SYNTH         0       ;# 1 = also run synthesis (needs HOLD_RESET_VALUE). Never runs implementation.
set OVERWRITE         1       ;# 1 = rebuild; existing project is backed up, not deleted
set BACKUP_EXISTING   1       ;# keep a timestamped backup before rebuilding
set JOBS              4
# -----------------------------------------------------------------------------

set PROJ_DIR "$ROOT_DIR/$PROJ_NAME"
set problems {}

proc problem {msg} {
    global problems
    lappend problems $msg
    puts "FAILED: $msg"
}

# run a body, log (do not abort) on error. Returns 1 on success, 0 on failure.
proc step {desc body} {
    if {[catch {uplevel 1 $body} err]} {
        problem "$desc -> $err"
        return 0
    }
    return 1
}

proc ps_set {key val} {
    global ps
    step "PS7 CONFIG.$key = $val" {
        set_property CONFIG.$key $val [get_bd_cells $ps]
    }
}

# copy an XDC and replace the I/O standard on every set_property line
proc make_xdc {src dst iostd} {
    set fh [open $src r]
    set txt [read $fh]
    close $fh
    regsub -all {IOSTANDARD[ \t]+[A-Za-z0-9_]+} $txt "IOSTANDARD $iostd" txt
    file mkdir [file dirname $dst]
    set fo [open $dst w]
    puts -nonewline $fo $txt
    close $fo
}

puts "=== polutry_farm build: Vivado [version -short] ==="
if {[version -short] ne "2024.1"} {
    puts "WARNING: this script was written for Vivado 2024.1, you are running [version -short]."
}

# ------------------------------- project -------------------------------------
file mkdir $ROOT_DIR
file mkdir $SRC_DIR
file mkdir $XDC_DIR
if {[file exists "$PROJ_DIR/$PROJ_NAME.xpr"] || [file isdirectory $PROJ_DIR]} {
    if {!$OVERWRITE} {
        error "Project already exists: $PROJ_DIR/$PROJ_NAME.xpr  (set OVERWRITE 1 to rebuild it)"
    }
    catch {close_project -quiet}
    if {$BACKUP_EXISTING} {
        set backup_dir "${PROJ_DIR}_backup_[clock format [clock seconds] -format %Y%m%d_%H%M%S]"
        file rename -force $PROJ_DIR $backup_dir
        puts "Existing project backed up to: $backup_dir"
    } else {
        file delete -force $PROJ_DIR
    }
} else {
    catch {close_project -quiet}
}
create_project $PROJ_NAME $PROJ_DIR -part $PART -force
set_property target_language Verilog [current_project]

# --------------------------- add your RTL files ------------------------------
set rtl_files {}
foreach pat {*.v *.vhd *.vhdl *.sv} {
    foreach f [lsort [glob -nocomplain -directory $SRC_DIR $pat]] {
        set t [file tail $f]
        if {[regexp -nocase {(_tb|^tb_|testbench|placeholder)} $t]} {
            puts "SKIP (testbench/placeholder): $t"
            continue
        }
        lappend rtl_files $f
    }
}
set module_list {}
if {[llength $rtl_files] == 0} {
    problem "no RTL files found in $SRC_DIR (copy your .v/.vhd files there and run again)"
} else {
    add_files -norecurse $rtl_files
    update_compile_order -fileset sources_1
    foreach f $rtl_files {
        set stem [file rootname [file tail $f]]
        if {[string tolower [file extension $f]] eq ".sv"} {
            puts "NOTE: $stem is SystemVerilog: it stays in the project but cannot be placed as a block."
            continue
        }
        lappend module_list $stem
    }
    puts "RTL files added: [llength $rtl_files]   (block candidates: $module_list)"
}

# ----------------------------- block design ----------------------------------
create_bd_design $BD_NAME

set ps processing_system7_0
create_bd_cell -type ip -vlnv xilinx.com:ip:processing_system7 $ps

# Import the MYIR IP-XACT XML preset through the PS7 configuration property.
# Do NOT use Presets -> Apply Configuration in the GUI for this XML: that dialog
# browses Tcl preset files. Apply the board XML here, then explicitly restore
# the PL/AXI settings required by this design below.
if {$PS_PRESET_XML ne "" && [file exists $PS_PRESET_XML]} {
    step "import MYIR PS7 XML preset $PS_PRESET_XML" {
        set_property CONFIG.PCW_IMPORT_BOARD_PRESET $PS_PRESET_XML [get_bd_cells $ps]
    }
} else {
    problem "MYIR PS7 preset XML not found. Expected 01_VIVADO/board/myir_ps_preset.xml (or .xml.xml)."
    puts "WARNING: do not use this project on hardware until the correct MYIR DDR/MIO preset is imported."
}

apply_bd_automation -rule xilinx.com:bd_rule:processing_system7 \
    -config {make_external "FIXED_IO, DDR" apply_board_preset "0" Master "Disable" Slave "Disable"} \
    [get_bd_cells $ps]

ps_set PCW_USE_M_AXI_GP0            1
ps_set PCW_EN_CLK0_PORT             1
ps_set PCW_EN_RST0_PORT             1
ps_set PCW_FPGA0_PERIPHERAL_FREQMHZ 100
ps_set PCW_USE_FABRIC_INTERRUPT     1
ps_set PCW_IRQ_F2P_INTR             1
if {$ENABLE_UART0_EMIO} {
    ps_set PCW_UART0_PERIPHERAL_ENABLE 1
    ps_set PCW_UART0_UART0_IO          {EMIO}
}
if {$ENABLE_I2C0_EMIO} {
    ps_set PCW_I2C0_PERIPHERAL_ENABLE 1
    ps_set PCW_I2C0_I2C0_IO           {EMIO}
}
if {$ENABLE_WDT} {
    ps_set PCW_WDT_PERIPHERAL_ENABLE 1
    ps_set PCW_WDT_PERIPHERAL_CLKSRC {CPU_1X}
}

# constants 1 / 0
foreach {n v} {one 1 zero 0} {
    create_bd_cell -type ip -vlnv xilinx.com:ip:xlconstant $n
    set_property -dict [list CONFIG.CONST_WIDTH 1 CONFIG.CONST_VAL $v] [get_bd_cells $n]
}

# ---- EMIO I2C0 and UART0 to the outside ----
if {$ENABLE_I2C0_EMIO} {
    step "I2C0 external interface" {
        make_bd_intf_pins_external [get_bd_intf_pins $ps/IIC_0]
    }
}
if {$ENABLE_UART0_EMIO} {
    step "UART0 TX/RX ports" {
        create_bd_port -dir O uart0_tx
        create_bd_port -dir I uart0_rx
        connect_bd_net [get_bd_pins $ps/UART0_TX] [get_bd_ports uart0_tx]
        connect_bd_net [get_bd_ports uart0_rx] [get_bd_pins $ps/UART0_RX]
        foreach sig {CTSN DSRN DCDN RIN} {
            set p [get_bd_pins -quiet $ps/UART0_$sig]
            if {[llength $p]} { connect_bd_net [get_bd_pins one/dout] $p }
        }
    }
}

# ---- AXI GPIO blocks ----
create_bd_cell -type ip -vlnv xilinx.com:ip:axi_gpio axi_gpio_out       ;# 32-bit relay output map
set_property -dict [list CONFIG.C_GPIO_WIDTH 32 CONFIG.C_ALL_OUTPUTS 1 \
    CONFIG.C_DOUT_DEFAULT 0x00000000] [get_bd_cells axi_gpio_out]

create_bd_cell -type ip -vlnv xilinx.com:ip:axi_gpio axi_gpio_in        ;# 16 digital inputs
set_property -dict [list CONFIG.C_GPIO_WIDTH 16 CONFIG.C_ALL_INPUTS 1] [get_bd_cells axi_gpio_in]

create_bd_cell -type ip -vlnv xilinx.com:ip:axi_gpio axi_gpio_hb        ;# heartbeat out + failsafe status in
set_property -dict [list CONFIG.C_GPIO_WIDTH 1 CONFIG.C_ALL_OUTPUTS 1 \
    CONFIG.C_IS_DUAL 1 CONFIG.C_GPIO2_WIDTH 1 CONFIG.C_ALL_INPUTS_2 1] [get_bd_cells axi_gpio_hb]

# ---- RS485: AXI UART 16550, RTS -> DE and /RE ----
create_bd_cell -type ip -vlnv xilinx.com:ip:axi_uart16550 uart_rs485
foreach sig {ctsn dsrn dcdn rin} {
    set p [get_bd_pins -quiet uart_rs485/$sig]
    if {[llength $p]} { connect_bd_net [get_bd_pins one/dout] $p }
}
set p [get_bd_pins -quiet uart_rs485/freeze]
if {[llength $p]} { connect_bd_net [get_bd_pins zero/dout] $p }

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

# UART interrupt -> PS IRQ_F2P
create_bd_cell -type ip -vlnv xilinx.com:ip:xlconcat irq_concat
set_property CONFIG.NUM_PORTS 1 [get_bd_cells irq_concat]
connect_bd_net [get_bd_pins uart_rs485/ip2intc_irpt] [get_bd_pins irq_concat/In0]
connect_bd_net [get_bd_pins irq_concat/dout] [get_bd_pins $ps/IRQ_F2P]

# ---- AXI interconnect + clock + reset, connected by hand ----
set slaves {axi_gpio_out axi_gpio_in axi_gpio_hb uart_rs485}
create_bd_cell -type ip -vlnv xilinx.com:ip:axi_interconnect axi_ic
set_property CONFIG.NUM_MI [llength $slaves] [get_bd_cells axi_ic]
create_bd_cell -type ip -vlnv xilinx.com:ip:proc_sys_reset rst_fclk0

set clk  [get_bd_pins $ps/FCLK_CLK0]
connect_bd_net $clk [get_bd_pins $ps/M_AXI_GP0_ACLK] [get_bd_pins rst_fclk0/slowest_sync_clk] \
    [get_bd_pins axi_ic/ACLK] [get_bd_pins axi_ic/S00_ACLK]
connect_bd_net [get_bd_pins $ps/FCLK_RESET0_N] [get_bd_pins rst_fclk0/ext_reset_in]
connect_bd_net [get_bd_pins rst_fclk0/interconnect_aresetn] [get_bd_pins axi_ic/ARESETN]
set rstn [get_bd_pins rst_fclk0/peripheral_aresetn]
connect_bd_net $rstn [get_bd_pins axi_ic/S00_ARESETN]
connect_bd_intf_net [get_bd_intf_pins $ps/M_AXI_GP0] [get_bd_intf_pins axi_ic/S00_AXI]

set i 0
foreach s $slaves {
    set m [format %02d $i]
    connect_bd_intf_net [get_bd_intf_pins axi_ic/M${m}_AXI] [get_bd_intf_pins $s/S_AXI]
    connect_bd_net $clk  [get_bd_pins axi_ic/M${m}_ACLK]    [get_bd_pins $s/s_axi_aclk]
    connect_bd_net $rstn [get_bd_pins axi_ic/M${m}_ARESETN] [get_bd_pins $s/s_axi_aresetn]
    incr i
}

# ---- digital inputs to the outside ----
if {$ONLY_USED_BITS} {
    # contract: 8 inputs used (bits 0..7). Upper 8 bits of the 16-bit GPIO are tied to 0.
    step "din[7:0] port + zero padding" {
        create_bd_port -dir I -from 7 -to 0 din
        create_bd_cell -type ip -vlnv xilinx.com:ip:xlconcat din_concat
        set_property -dict [list CONFIG.NUM_PORTS 2 CONFIG.IN0_WIDTH 8 CONFIG.IN1_WIDTH 8] [get_bd_cells din_concat]
        create_bd_cell -type ip -vlnv xilinx.com:ip:xlconstant din_zero8
        set_property -dict [list CONFIG.CONST_WIDTH 8 CONFIG.CONST_VAL 0] [get_bd_cells din_zero8]
        connect_bd_net [get_bd_ports din] [get_bd_pins din_concat/In0]
        connect_bd_net [get_bd_pins din_zero8/dout] [get_bd_pins din_concat/In1]
        connect_bd_net [get_bd_pins din_concat/dout] [get_bd_pins axi_gpio_in/gpio_io_i]
    }
} else {
    create_bd_port -dir I -from 15 -to 0 din
    connect_bd_net [get_bd_ports din] [get_bd_pins axi_gpio_in/gpio_io_i]
}

# ---- your RTL modules placed as blocks ----
set unconnected {}
foreach mod $module_list {
    if {[lsearch -exact $NO_BLOCK_MODULES $mod] >= 0} {
        puts "SKIP block (listed in NO_BLOCK_MODULES): $mod"
        continue
    }
    set cell ${mod}_0
    if {![step "place module $mod as a block" {create_bd_cell -type module -reference $mod $cell}]} { continue }

    if {$mod eq "poultry_failsafe"} {
        # contactor polarity: never guessed
        if {$HOLD_RESET_VALUE ne ""} {
            if {![regexp {^[0-9A-Fa-f]{8}$} $HOLD_RESET_VALUE]} {
                problem "HOLD_RESET_VALUE must be exactly 8 hex digits (got: $HOLD_RESET_VALUE)"
            } else {
                set dec [expr "0x$HOLD_RESET_VALUE"]
                set ok 0
                set err ""
                foreach fmt [list "32'h$HOLD_RESET_VALUE" "0x$HOLD_RESET_VALUE" $dec] {
                    if {![catch {set_property CONFIG.HOLD_RESET_VALUE $fmt [get_bd_cells $cell]} err]} { set ok 1; break }
                }
                if {$ok} {
                    puts "HOLD_RESET_VALUE read back: [get_property CONFIG.HOLD_RESET_VALUE [get_bd_cells $cell]]   (check it equals $HOLD_RESET_VALUE)"
                } else {
                    problem "could not set HOLD_RESET_VALUE on $cell: $err"
                }
            }
        } else {
            puts "WARNING: HOLD_RESET_VALUE is empty. The block diagram is built, but synthesis is skipped and the design must NOT go on the board."
        }
        step "wire poultry_failsafe" {
            connect_bd_net $clk  [get_bd_pins $cell/clk]
            connect_bd_net $rstn [get_bd_pins $cell/rstn]
            connect_bd_net [get_bd_pins axi_gpio_hb/gpio_io_o]  [get_bd_pins $cell/heartbeat_in]
            connect_bd_net [get_bd_pins axi_gpio_out/gpio_io_o] [get_bd_pins $cell/relay_in]
            if {$ONLY_USED_BITS} {
                # contract: relay bits 0..29 used, 30..31 spare
                create_bd_cell -type ip -vlnv xilinx.com:ip:xlslice relay_slice
                set_property -dict [list CONFIG.DIN_WIDTH 32 CONFIG.DIN_FROM 29 CONFIG.DIN_TO 0 \
                    CONFIG.DOUT_WIDTH 30] [get_bd_cells relay_slice]
                create_bd_port -dir O -from 29 -to 0 relay_out
                connect_bd_net [get_bd_pins $cell/relay_out] [get_bd_pins relay_slice/Din]
                connect_bd_net [get_bd_pins relay_slice/Dout] [get_bd_ports relay_out]
            } else {
                create_bd_port -dir O -from 31 -to 0 relay_out
                connect_bd_net [get_bd_pins $cell/relay_out] [get_bd_ports relay_out]
            }
            create_bd_port -dir I estop_ok
            connect_bd_net [get_bd_ports estop_ok] [get_bd_pins $cell/estop_ok]
            create_bd_port -dir O alarm_force
            connect_bd_net [get_bd_pins $cell/alarm_force] [get_bd_ports alarm_force]
            create_bd_port -dir O override_o
            connect_bd_net [get_bd_pins $cell/failsafe_active] [get_bd_pins axi_gpio_hb/gpio2_io_i] [get_bd_ports override_o]
        }
    } else {
        # any other module: connect only obvious clock/reset pins, list the rest
        foreach p [get_bd_pins -quiet $cell/*] {
            set pn [get_property NAME $p]
            set pl [string tolower $pn]
            if {[lsearch -exact {clk aclk clock clk_i s_axi_aclk} $pl] >= 0} {
                step "clock $cell/$pn" { connect_bd_net $clk $p }
            } elseif {[lsearch -exact {rstn resetn aresetn rst_n reset_n rstn_i} $pl] >= 0} {
                step "reset $cell/$pn" { connect_bd_net $rstn $p }
            } else {
                lappend unconnected "$cell/$pn"
            }
        }
    }
}
if {[lsearch -exact $module_list poultry_failsafe] < 0} {
    puts "WARNING: poultry_failsafe.v not found in $SRC_DIR: relay_out/estop_ok/alarm_force/override_o are NOT created."
}

# ---- addresses, layout, validate, save ----
step "assign addresses" { assign_bd_address }
regenerate_bd_layout
step "validate block design" { validate_bd_design }
save_bd_design

set map_file "$ROOT_DIR/axi_address_map.csv"
if {![catch {set fh [open $map_file w]}]} {
    puts $fh "segment,offset,range"
    foreach seg [get_bd_addr_segs -of_objects [get_bd_addr_spaces $ps/Data]] {
        puts $fh "[get_property NAME $seg],[get_property OFFSET $seg],[get_property RANGE $seg]"
    }
    close $fh
    puts "Address map written: $map_file"
}

# ---- wrapper ----
set bd_file [get_files "$BD_NAME.bd"]
step "generate output products" { generate_target all $bd_file }
set wrap ""
catch {set wrap [make_wrapper -files $bd_file -top]}
if {$wrap eq "" || ![file exists $wrap]} {
    set wrap [lindex [concat \
        [glob -nocomplain "$PROJ_DIR/$PROJ_NAME.gen/sources_1/bd/$BD_NAME/hdl/${BD_NAME}_wrapper.v"] \
        [glob -nocomplain "$PROJ_DIR/$PROJ_NAME.srcs/sources_1/bd/$BD_NAME/hdl/${BD_NAME}_wrapper.v"]] 0]
}
if {$wrap ne "" && [file exists $wrap]} {
    add_files -norecurse $wrap
    set_property top ${BD_NAME}_wrapper [current_fileset]
    update_compile_order -fileset sources_1
    puts "Wrapper added: $wrap"
} else {
    problem "wrapper file not found (Sources window: right-click the .bd -> Create HDL Wrapper)"
}

# ---- pin constraints (only after you confirmed the bank 35 voltage) ----
set xdc_added {}
if {$BANK35_IOSTD eq ""} {
    puts "WARNING: BANK35_IOSTD is empty -> NO pin constraints were added. Measure SOM pad B1 (VDDIO_35_PL), then set it."
} elseif {![regexp {^LVCMOS(12|15|18|25|33)$} $BANK35_IOSTD]} {
    problem "BANK35_IOSTD must be one of LVCMOS12 LVCMOS15 LVCMOS18 LVCMOS25 LVCMOS33 (got: $BANK35_IOSTD)"
} else {
    set xdc_list {pins_B_edge.xdc}
    if {$ADD_D_EDGE_XDC} { lappend xdc_list pins_D_edge_UNVERIFIED.xdc }
    foreach x $xdc_list {
        if {![file exists "$XDC_DIR/$x"]} { problem "XDC not found: $XDC_DIR/$x"; continue }
        step "add constraints $x ($BANK35_IOSTD)" {
            make_xdc "$XDC_DIR/$x" "$XDC_DIR/generated/$x" $BANK35_IOSTD
            add_files -fileset constrs_1 -norecurse "$XDC_DIR/generated/$x"
            lappend xdc_added $x
        }
    }
}

# ---- optional synthesis only (never implementation, never bitstream) ----
if {$RUN_SYNTH} {
    if {$HOLD_RESET_VALUE eq ""} {
        problem "synthesis skipped: HOLD_RESET_VALUE is empty"
    } else {
        launch_runs synth_1 -jobs $JOBS
        wait_on_run synth_1
        puts "synth_1 progress: [get_property PROGRESS [get_runs synth_1]]"
    }
}

# ------------------------------- summary -------------------------------------
puts ""
puts "================= SUMMARY ================="
puts "Project : $PROJ_DIR/$PROJ_NAME.xpr"
puts "PS preset: [expr {$PS_PRESET_XML ne "" ? $PS_PRESET_XML : {NOT FOUND}}]"
puts "XDC added: [expr {[llength $xdc_added] ? $xdc_added : {none (PL bank voltage not confirmed)}}]"
if {$ONLY_USED_BITS} {
    puts "Ports with NO pin in the shipped XDC files: uart0_tx, uart0_rx (and everything on the D edge unless ADD_D_EDGE_XDC = 1)"
}
if {[llength $unconnected]} {
    puts "Ports of your other blocks NOT connected (connect them in the diagram):"
    foreach u $unconnected { puts "   $u" }
}
if {[llength $problems]} {
    puts "[llength $problems] step(s) FAILED:"
    foreach pr $problems { puts "   - $pr" }
} else {
    puts "No failed steps."
}
puts "NEXT: check the block diagram and the pins, then synthesis -> implementation -> bitstream -> export hardware (XSA)."
puts "==========================================="

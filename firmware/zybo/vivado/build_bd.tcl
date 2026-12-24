# build_bd.tcl - Chaos Highway Zybo block design (Vivado 2026.1)
# Usage: with empty block design 'system' open, in Tcl Console:
#   source C:/chaos/build_bd.tcl

# ---- 1. Zynq PS + board preset ----
create_bd_cell -type ip -vlnv xilinx.com:ip:processing_system7 processing_system7_0
apply_bd_automation -rule xilinx.com:bd_rule:processing_system7 \
  -config {make_external "FIXED_IO, DDR" apply_board_preset "1" Master "Disable" Slave "Disable"} \
  [get_bd_cells processing_system7_0]
set_property -dict [list \
  CONFIG.PCW_USE_M_AXI_GP0 {1} \
  CONFIG.PCW_USE_FABRIC_INTERRUPT {1} \
  CONFIG.PCW_IRQ_F2P_INTR {1} \
  CONFIG.PCW_I2C0_PERIPHERAL_ENABLE {1} \
  CONFIG.PCW_I2C0_I2C0_IO {EMIO} \
  CONFIG.PCW_FPGA0_PERIPHERAL_FREQMHZ {100} \
  CONFIG.PCW_TTC0_PERIPHERAL_ENABLE {1} \
] [get_bd_cells processing_system7_0]

# ---- 2. UART Lite x2 ----
create_bd_cell -type ip -vlnv xilinx.com:ip:axi_uartlite uart_radio
set_property CONFIG.C_BAUDRATE {115200} [get_bd_cells uart_radio]
create_bd_cell -type ip -vlnv xilinx.com:ip:axi_uartlite uart_uno
set_property CONFIG.C_BAUDRATE {38400} [get_bd_cells uart_uno]

# ---- 3. GPIO x2 ----
create_bd_cell -type ip -vlnv xilinx.com:ip:axi_gpio gpio_panel
set_property -dict [list \
  CONFIG.C_ALL_INPUTS {1}   CONFIG.C_GPIO_WIDTH {4} \
  CONFIG.C_IS_DUAL {1} \
  CONFIG.C_ALL_INPUTS_2 {1} CONFIG.C_GPIO2_WIDTH {4} \
  CONFIG.C_INTERRUPT_PRESENT {1} \
] [get_bd_cells gpio_panel]
create_bd_cell -type ip -vlnv xilinx.com:ip:axi_gpio gpio_out
set_property -dict [list \
  CONFIG.C_ALL_OUTPUTS {1}   CONFIG.C_GPIO_WIDTH {4} \
  CONFIG.C_IS_DUAL {1} \
  CONFIG.C_ALL_OUTPUTS_2 {1} CONFIG.C_GPIO2_WIDTH {2} \
] [get_bd_cells gpio_out]

# ---- 4. Interrupt concat ----
create_bd_cell -type ip -vlnv xilinx.com:ip:xlconcat xlconcat_0
set_property CONFIG.NUM_PORTS {3} [get_bd_cells xlconcat_0]
connect_bd_net [get_bd_pins uart_radio/interrupt]     [get_bd_pins xlconcat_0/In0]
connect_bd_net [get_bd_pins uart_uno/interrupt]       [get_bd_pins xlconcat_0/In1]
connect_bd_net [get_bd_pins gpio_panel/ip2intc_irpt]  [get_bd_pins xlconcat_0/In2]
connect_bd_net [get_bd_pins xlconcat_0/dout]          [get_bd_pins processing_system7_0/IRQ_F2P]

# ---- 5. AXI automation (S_AXI only) ----
foreach ip {uart_radio uart_uno gpio_panel gpio_out} {
  apply_bd_automation -rule xilinx.com:bd_rule:axi4 \
    -config [list Clk_master {Auto} Clk_slave {Auto} Clk_xbar {Auto} \
                  Master {/processing_system7_0/M_AXI_GP0} Slave "/$ip/S_AXI" \
                  intc_ip {Auto} master_apm {0}] \
    [get_bd_intf_pins $ip/S_AXI]
}

# ---- 6. External ports (names used in xdc) ----
create_bd_intf_port -mode Master -vlnv xilinx.com:interface:uart_rtl:1.0 uart_radio
connect_bd_intf_net [get_bd_intf_pins uart_radio/UART] [get_bd_intf_ports uart_radio]
create_bd_intf_port -mode Master -vlnv xilinx.com:interface:uart_rtl:1.0 uart_uno
connect_bd_intf_net [get_bd_intf_pins uart_uno/UART]   [get_bd_intf_ports uart_uno]
create_bd_intf_port -mode Master -vlnv xilinx.com:interface:gpio_rtl:1.0 btn
connect_bd_intf_net [get_bd_intf_pins gpio_panel/GPIO]  [get_bd_intf_ports btn]
create_bd_intf_port -mode Master -vlnv xilinx.com:interface:gpio_rtl:1.0 sw
connect_bd_intf_net [get_bd_intf_pins gpio_panel/GPIO2] [get_bd_intf_ports sw]
create_bd_intf_port -mode Master -vlnv xilinx.com:interface:gpio_rtl:1.0 led
connect_bd_intf_net [get_bd_intf_pins gpio_out/GPIO]    [get_bd_intf_ports led]
create_bd_intf_port -mode Master -vlnv xilinx.com:interface:gpio_rtl:1.0 dbg
connect_bd_intf_net [get_bd_intf_pins gpio_out/GPIO2]   [get_bd_intf_ports dbg]
create_bd_intf_port -mode Master -vlnv xilinx.com:interface:iic_rtl:1.0 iic_0
connect_bd_intf_net [get_bd_intf_pins processing_system7_0/IIC_0] [get_bd_intf_ports iic_0]

# ---- 7. Layout, validate, save ----
regenerate_bd_layout
validate_bd_design
save_bd_design
puts "=== build_bd.tcl done: success if no ERROR above ==="

## Chaos Highway - Zybo Z7-20 constraints (only the pins we use)

## Switches -> gpio_panel ch2 (sw)
set_property -dict { PACKAGE_PIN G15   IOSTANDARD LVCMOS33 } [get_ports { sw_tri_i[0] }]; #Sch=sw[0]
set_property -dict { PACKAGE_PIN P15   IOSTANDARD LVCMOS33 } [get_ports { sw_tri_i[1] }]; #Sch=sw[1]
set_property -dict { PACKAGE_PIN W13   IOSTANDARD LVCMOS33 } [get_ports { sw_tri_i[2] }]; #Sch=sw[2]
set_property -dict { PACKAGE_PIN T16   IOSTANDARD LVCMOS33 } [get_ports { sw_tri_i[3] }]; #Sch=sw[3]

## Buttons -> gpio_panel ch1 (btn)
set_property -dict { PACKAGE_PIN K18   IOSTANDARD LVCMOS33 } [get_ports { btn_tri_i[0] }]; #Sch=btn[0]
set_property -dict { PACKAGE_PIN P16   IOSTANDARD LVCMOS33 } [get_ports { btn_tri_i[1] }]; #Sch=btn[1]
set_property -dict { PACKAGE_PIN K19   IOSTANDARD LVCMOS33 } [get_ports { btn_tri_i[2] }]; #Sch=btn[2]
set_property -dict { PACKAGE_PIN Y16   IOSTANDARD LVCMOS33 } [get_ports { btn_tri_i[3] }]; #Sch=btn[3]

## LEDs -> gpio_out ch1 (led)
set_property -dict { PACKAGE_PIN M14   IOSTANDARD LVCMOS33 } [get_ports { led_tri_o[0] }]; #Sch=led[0]
set_property -dict { PACKAGE_PIN M15   IOSTANDARD LVCMOS33 } [get_ports { led_tri_o[1] }]; #Sch=led[1]
set_property -dict { PACKAGE_PIN G14   IOSTANDARD LVCMOS33 } [get_ports { led_tri_o[2] }]; #Sch=led[2]
set_property -dict { PACKAGE_PIN D18   IOSTANDARD LVCMOS33 } [get_ports { led_tri_o[3] }]; #Sch=led[3]

## Pmod JB1/JB2 -> gpio_out ch2 (dbg, logic analyzer)
set_property -dict { PACKAGE_PIN V8    IOSTANDARD LVCMOS33 } [get_ports { dbg_tri_o[0] }]; #Sch=jb_p[1]
set_property -dict { PACKAGE_PIN W8    IOSTANDARD LVCMOS33 } [get_ports { dbg_tri_o[1] }]; #Sch=jb_n[1]

## Pmod JC1/JC2 -> IIC_0 (OLED)
set_property -dict { PACKAGE_PIN V15   IOSTANDARD LVCMOS33 PULLUP true } [get_ports { iic_0_scl_io }]; #Sch=jc_p[1]
set_property -dict { PACKAGE_PIN W15   IOSTANDARD LVCMOS33 PULLUP true } [get_ports { iic_0_sda_io }]; #Sch=jc_n[1]

## Pmod JD1/JD2 -> uart_uno (38400, via level shifter to Uno)
set_property -dict { PACKAGE_PIN T14   IOSTANDARD LVCMOS33 } [get_ports { uart_uno_txd }]; #Sch=jd_p[1]
set_property -dict { PACKAGE_PIN T15   IOSTANDARD LVCMOS33 } [get_ports { uart_uno_rxd }]; #Sch=jd_n[1]

## Pmod JE1/JE2 -> uart_radio (115200, ESP32 #0)
set_property -dict { PACKAGE_PIN V12   IOSTANDARD LVCMOS33 } [get_ports { uart_radio_txd }]; #Sch=je[1]
set_property -dict { PACKAGE_PIN W16   IOSTANDARD LVCMOS33 } [get_ports { uart_radio_rxd }]; #Sch=je[2]

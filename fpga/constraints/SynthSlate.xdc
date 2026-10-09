## SynthSlate Cora Z7-07S constraints: current I2S/MIDI/display plus XPT2046.

## PL 125 MHz system clock
set_property -dict { PACKAGE_PIN H16 IOSTANDARD LVCMOS33 } [get_ports { clk }]
create_clock -name sys_clk_pin -period 8.00 -waveform {0 4} [get_ports { clk }]

## Pmod JA / I2S2
set_property -dict { PACKAGE_PIN Y18 IOSTANDARD LVCMOS33 } [get_ports { mclk[1] }]
set_property -dict { PACKAGE_PIN Y19 IOSTANDARD LVCMOS33 } [get_ports { ws[1] }]
set_property -dict { PACKAGE_PIN Y16 IOSTANDARD LVCMOS33 } [get_ports { sclk[1] }]
set_property -dict { PACKAGE_PIN Y17 IOSTANDARD LVCMOS33 } [get_ports { sd_tx }]
set_property -dict { PACKAGE_PIN U18 IOSTANDARD LVCMOS33 } [get_ports { mclk[0] }]
set_property -dict { PACKAGE_PIN U19 IOSTANDARD LVCMOS33 } [get_ports { ws[0] }]
set_property -dict { PACKAGE_PIN W18 IOSTANDARD LVCMOS33 } [get_ports { sclk[0] }]

## PS UART1 through EMIO; retained for later physical MIDI work
set_property -dict { PACKAGE_PIN W14 IOSTANDARD LVCMOS33 } \
    [get_ports { midi_uart_rxd }]
set_property -dict { PACKAGE_PIN Y14 IOSTANDARD LVCMOS33 } \
    [get_ports { midi_uart_txd }]

## ILI9488 display, ChipKit D0-D4
set_property -dict { PACKAGE_PIN U14 IOSTANDARD LVCMOS33 } \
    [get_ports { ck_io0_SCK }]
set_property -dict { PACKAGE_PIN V13 IOSTANDARD LVCMOS33 } \
    [get_ports { ck_io1_MOSI }]
set_property -dict { PACKAGE_PIN T14 IOSTANDARD LVCMOS33 } \
    [get_ports { ck_io2_DC }]
set_property -dict { PACKAGE_PIN T15 IOSTANDARD LVCMOS33 } \
    [get_ports { ck_io3_RST }]
set_property -dict { PACKAGE_PIN V17 IOSTANDARD LVCMOS33 } \
    [get_ports { ck_io4_CS }]

## XPT2046 touch, ChipKit D5-D7
set_property -dict { PACKAGE_PIN V18 IOSTANDARD LVCMOS33 } \
    [get_ports { ck_io5_TOUCH_MISO }]
set_property -dict { PACKAGE_PIN R17 IOSTANDARD LVCMOS33 } \
    [get_ports { ck_io6_TOUCH_CS }]
set_property -dict { PACKAGE_PIN R14 IOSTANDARD LVCMOS33 PULLUP true } \
    [get_ports { ck_io7_TOUCH_IRQ }]

## So Vivado doesn't yell at me
set_clock_groups -asynchronous \
    -group [get_clocks clk_fpga_0] \
    -group [get_clocks clk_out1_design_1_clk_wiz_0_0_1]

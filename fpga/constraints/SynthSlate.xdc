# Assigns the Cora Z7-07S clock, audio, MIDI, display and touch signals to
# FPGA package pins. The external signal pins use 3.3 V LVCMOS I/O.

# 125 MHz system-clock input.
set_property -dict { PACKAGE_PIN H16 IOSTANDARD LVCMOS33 } [get_ports { clk }]

# Pmod JA audio signals.
set_property -dict { PACKAGE_PIN Y18 IOSTANDARD LVCMOS33 } [get_ports { mclk[1] }]
set_property -dict { PACKAGE_PIN Y19 IOSTANDARD LVCMOS33 } [get_ports { ws[1] }]
set_property -dict { PACKAGE_PIN Y16 IOSTANDARD LVCMOS33 } [get_ports { sclk[1] }]
set_property -dict { PACKAGE_PIN Y17 IOSTANDARD LVCMOS33 } [get_ports { sd_tx }]
set_property -dict { PACKAGE_PIN U18 IOSTANDARD LVCMOS33 } [get_ports { mclk[0] }]
set_property -dict { PACKAGE_PIN U19 IOSTANDARD LVCMOS33 } [get_ports { ws[0] }]
set_property -dict { PACKAGE_PIN W18 IOSTANDARD LVCMOS33 } [get_ports { sclk[0] }]

# PS UART1 MIDI signals.
set_property -dict { PACKAGE_PIN R18 IOSTANDARD LVCMOS33 } [get_ports { midi_uart_rxd }]
set_property -dict { PACKAGE_PIN R14 IOSTANDARD LVCMOS33 } [get_ports { midi_uart_txd }]

# Display SPI and control signals.
set_property -dict { PACKAGE_PIN L17 IOSTANDARD LVCMOS33 } \
    [get_ports { ck_io37_SCK }]
set_property -dict { PACKAGE_PIN H17 IOSTANDARD LVCMOS33 } \
    [get_ports { ck_io38_MOSI }]
set_property -dict { PACKAGE_PIN H18 IOSTANDARD LVCMOS33 } \
    [get_ports { ck_io39_DC }]
set_property -dict { PACKAGE_PIN G18 IOSTANDARD LVCMOS33 } \
    [get_ports { ck_io40_RST }]
set_property -dict { PACKAGE_PIN L20 IOSTANDARD LVCMOS33 } \
    [get_ports { ck_io41_CS }]

# Touch interrupt, input data and chip select.
set_property -dict { PACKAGE_PIN P18 IOSTANDARD LVCMOS33 PULLUP true } [get_ports { ck_io34_TOUCH_IRQ}]
set_property -dict { PACKAGE_PIN N17 IOSTANDARD LVCMOS33 } [get_ports { ck_io35_TOUCH_MISO }]
set_property -dict { PACKAGE_PIN M17 IOSTANDARD LVCMOS33 } [get_ports { ck_io36_TOUCH_CS }]

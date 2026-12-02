/*
 * Defines the peripheral connections and application control settings.
 *
 * Peripheral addresses are obtained from the generated Vitis platform. The
 * constants select PS GPIO indices, SPI devices, touch calibration, MIDI baud
 * rate, AXI register addresses and the SD preset volume.
 */

#ifndef SYNTHSLATE_SYNTH_BOARD_CONFIG_H
#define SYNTHSLATE_SYNTH_BOARD_CONFIG_H

#include "xparameters.h"

// The SDT platform identifies peripherals by base address. Older driver names use device IDs.
#ifndef SYNTH_DISPLAY_SPI_LOOKUP_KEY
#if defined(SDT) && defined(XPAR_XSPIPS_0_BASEADDR)
#define SYNTH_DISPLAY_SPI_LOOKUP_KEY XPAR_XSPIPS_0_BASEADDR
#elif defined(SDT) && defined(XPAR_PS7_SPI_0_BASEADDR)
#define SYNTH_DISPLAY_SPI_LOOKUP_KEY XPAR_PS7_SPI_0_BASEADDR
#elif defined(XPAR_XSPIPS_0_DEVICE_ID)
#define SYNTH_DISPLAY_SPI_LOOKUP_KEY XPAR_XSPIPS_0_DEVICE_ID
#elif defined(XPAR_PS7_SPI_0_DEVICE_ID)
#define SYNTH_DISPLAY_SPI_LOOKUP_KEY XPAR_PS7_SPI_0_DEVICE_ID
#else
#error "Set SYNTH_DISPLAY_SPI_LOOKUP_KEY from the SPI0 entry in xparameters.h"
#endif
#endif

#ifndef SYNTH_MIDI_UART_LOOKUP_KEY
#if defined(SDT) && defined(XPAR_XUARTPS_1_BASEADDR)
#define SYNTH_MIDI_UART_LOOKUP_KEY XPAR_XUARTPS_1_BASEADDR
#elif defined(SDT) && defined(XPAR_UART1_BASEADDR)
#define SYNTH_MIDI_UART_LOOKUP_KEY XPAR_UART1_BASEADDR
#elif defined(XPAR_XUARTPS_1_DEVICE_ID)
#define SYNTH_MIDI_UART_LOOKUP_KEY XPAR_XUARTPS_1_DEVICE_ID
#elif defined(XPAR_PS7_UART_1_DEVICE_ID)
#define SYNTH_MIDI_UART_LOOKUP_KEY XPAR_PS7_UART_1_DEVICE_ID
#else
#error "Set SYNTH_MIDI_UART_LOOKUP_KEY from the UART1 entry in xparameters.h"
#endif
#endif

#ifndef SYNTH_DISPLAY_GPIO_LOOKUP_KEY
#if defined(SDT) && defined(XPAR_XGPIOPS_0_BASEADDR)
#define SYNTH_DISPLAY_GPIO_LOOKUP_KEY XPAR_XGPIOPS_0_BASEADDR
#elif defined(SDT) && defined(XPAR_PS7_GPIO_0_BASEADDR)
#define SYNTH_DISPLAY_GPIO_LOOKUP_KEY XPAR_PS7_GPIO_0_BASEADDR
#elif defined(XPAR_XGPIOPS_0_DEVICE_ID)
#define SYNTH_DISPLAY_GPIO_LOOKUP_KEY XPAR_XGPIOPS_0_DEVICE_ID
#elif defined(XPAR_PS7_GPIO_0_DEVICE_ID)
#define SYNTH_DISPLAY_GPIO_LOOKUP_KEY XPAR_PS7_GPIO_0_DEVICE_ID
#else
#error "Set SYNTH_DISPLAY_GPIO_LOOKUP_KEY from the PS GPIO entry in xparameters.h"
#endif
#endif

// PS GPIO indices 54..56 address EMIO bits 0..2: LCD reset, data/command and touch interrupt.
#define SYNTH_DISPLAY_RST_GPIO       54U
#define SYNTH_DISPLAY_DC_GPIO        55U
#define SYNTH_TOUCH_IRQ_GPIO         56U

// A 125 MHz reference gives 15.625 MHz for LCD transfers and 1.953125 MHz for touch conversions.
#define SYNTH_DISPLAY_SPI_SELECT     0U
#define SYNTH_TOUCH_SPI_SELECT       1U
#define SYNTH_DISPLAY_ROTATION       1U

// AXI register addresses assigned by create_bd.tcl.
#define SYNTH_MIDI_GPIO_BASEADDR      0x41200000U
#define SYNTH_WAVETABLE_GPIO_BASEADDR 0x41210000U

// The PLAY button uses MIDI note 60, with fixed gain in the voice engine.
#define SYNTH_AUDITION_NOTE          60U
#define SYNTH_AUDITION_VELOCITY      48U

#define SYNTH_MIDI_BAUD_RATE         31250U
#define SYNTH_MIDI_LOG_EVENTS        1

// Enables the four-target coordinate calibration during startup.
#define SYNTH_TOUCH_RUN_CALIBRATION  1
#define SYNTH_TOUCH_RAW_X_MIN        200U
#define SYNTH_TOUCH_RAW_X_MAX        3900U
#define SYNTH_TOUCH_RAW_Y_MIN        200U
#define SYNTH_TOUCH_RAW_Y_MAX        3900U
#define SYNTH_TOUCH_SWAP_AXES        false
#define SYNTH_TOUCH_INVERT_X         false
#define SYNTH_TOUCH_INVERT_Y         false

// Consecutive released polls required to finish a stroke. Twelve 5 ms intervals equal about 60 ms.
#define SYNTH_TOUCH_RELEASE_DEBOUNCE_POLLS 12U

// Motion thresholds in screen pixels for confirming a large coordinate change.
#define SYNTH_TOUCH_MAX_JUMP_X_PIXELS       72
#define SYNTH_TOUCH_MAX_JUMP_Y_PIXELS       56
#define SYNTH_TOUCH_JUMP_CONFIRM_PIXELS     36

// Number of touchscreen coefficient steps and preview-resolution steps.
#define SYNTH_MORPH_CONTROL_STEPS           128U
#define SYNTH_MORPH_PREVIEW_STEPS           16U

// Logical drive 2 selects the second physical partition of SD0.
#define SYNTH_PRESET_VOLUME                 "2:"

#endif

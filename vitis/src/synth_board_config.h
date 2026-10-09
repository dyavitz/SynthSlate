#ifndef SYNTHSLATE_SYNTH_BOARD_CONFIG_H
#define SYNTHSLATE_SYNTH_BOARD_CONFIG_H

#include "xparameters.h"

// Vitis 2024.2 SDT BSPs use peripheral base addresses as lookup keys, while
// older standalone BSPs use device IDs. These fallbacks support both styles.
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

// PS GPIO EMIO mapping. Zynq-7000 EMIO GPIO bit 0 is XGpioPs pin 54.
#define SYNTH_DISPLAY_RST_GPIO       54U
#define SYNTH_DISPLAY_DC_GPIO        55U
#define SYNTH_TOUCH_IRQ_GPIO         56U

// LCD is SPI0 SS0 at 125 MHz / 8 = 15.625 MHz. XPT2046 is SPI0 SS1 at
// 125 MHz / 64 = 1.953125 MHz. Both use SPI mode 0.
#define SYNTH_DISPLAY_SPI_SELECT     0U
#define SYNTH_TOUCH_SPI_SELECT       1U
#define SYNTH_DISPLAY_ROTATION       1U

// These must match Address Editor after the Vivado edits in GUIDE.md.
#define SYNTH_MIDI_GPIO_BASEADDR      0x41200000U
#define SYNTH_WAVETABLE_GPIO_BASEADDR 0x41210000U

// A quiet test note used by the on-screen PLAY/STOP button. Velocity is kept
// for MIDI compatibility; the current PL safety gain controls actual level.
#define SYNTH_AUDITION_NOTE          60U
#define SYNTH_AUDITION_VELOCITY      48U

// Hardware MIDI IN on PS UART1. Event logging is intentionally limited to
// complete notes and all-sound-off messages, never timing clock bytes.
#define SYNTH_MIDI_BAUD_RATE         31250U
#define SYNTH_MIDI_LOG_EVENTS        1

// Calibrate at each boot. After a successful run, copy the UART values into
// the fixed constants below and set this to 0 if you prefer no boot prompts.
#define SYNTH_TOUCH_RUN_CALIBRATION  1
#define SYNTH_TOUCH_RAW_X_MIN        200U
#define SYNTH_TOUCH_RAW_X_MAX        3900U
#define SYNTH_TOUCH_RAW_Y_MIN        200U
#define SYNTH_TOUCH_RAW_Y_MAX        3900U
#define SYNTH_TOUCH_SWAP_AXES        false
#define SYNTH_TOUCH_INVERT_X         false
#define SYNTH_TOUCH_INVERT_Y         false

// The main loop polls touch every 5 ms. Require this many consecutive
// released polls before ending a stroke, so brief XPT2046 PENIRQ dropouts
// while dragging the stylus do not split or prematurely commit the drawing.
#define SYNTH_TOUCH_RELEASE_DEBOUNCE_POLLS 12U

// Reject a single physically implausible mapped-coordinate jump, but accept a
// genuinely fast move once a second nearby sample confirms it. A temporal
// median is applied after this gate, so ordinary one-sample XPT2046 spikes do
// not become jagged lines in the waveform editor.
#define SYNTH_TOUCH_MAX_JUMP_X_PIXELS       72
#define SYNTH_TOUCH_MAX_JUMP_Y_PIXELS       56
#define SYNTH_TOUCH_JUMP_CONFIRM_PIXELS     36

// Morph motion sends only a 16-bit target to the PL. The FPGA slews between
// targets at the audio sample rate; these values control touch granularity and
// the slower SPI-LCD preview cadence independently.
#define SYNTH_MORPH_CONTROL_STEPS           128U
#define SYNTH_MORPH_PREVIEW_STEPS           16U

// Production SD layout: partition 1 contains BOOT.BIN and partition 2 contains
// presets. XilFFS must have multi-partition support enabled and logical volume
// 2 mapped to physical SD partition 2 as described in GUIDE.md.
#define SYNTH_PRESET_VOLUME                 "2:"

#endif // SYNTHSLATE_SYNTH_BOARD_CONFIG_H

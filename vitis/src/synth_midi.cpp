/*
 * Receives MIDI bytes on PS UART1 and dispatches complete messages.
 *
 * The UART interrupt handler stores incoming bytes in a queue. The application
 * reads that queue, parses messages and sends notes and pitch bend to the FPGA.
 * Changed modulation-wheel values update the GUI's morph control.
 */

#include "synth_midi.h"

#include <stdint.h>

#include "synth_board_config.h"
#include "synth_midi_parser.h"
#include "synth_performance.h"
#include "synth_pl_port.h"
#include "xil_printf.h"
#include "xstatus.h"
#include "xuartps.h"

#if defined(SDT)
#include "xinterrupt_wrap.h"
#else
#error "This SynthSlate MIDI module targets the Vitis 2024.2 SDT standalone BSP."
#endif

namespace synthslate {
namespace {

static const uint16_t kRingSize = 1024U;
static const uint16_t kRingMask = kRingSize - 1U;

XUartPs gMidiUart;
uint8_t gInterruptByte = 0U;
volatile uint8_t gByteRing[kRingSize];
volatile uint16_t gRingHead = 0U;
volatile uint16_t gRingTail = 0U;
volatile uint32_t gDroppedBytes = 0U;
volatile uint32_t gReceiveErrors = 0U;
uint32_t gReportedDroppedBytes = 0U;
uint32_t gReportedReceiveErrors = 0U;
bool gMidiReady = false;
MidiStreamParser gParser;
MidiMorphInput gMorphInput;

/*
 * Stores an interrupt-received byte in the circular queue. A full
 * queue increments the dropped-byte counter for later error recovery.
 */
static void pushInterruptByte(uint8_t byte) {
    const uint16_t next = static_cast<uint16_t>((gRingHead + 1U) & kRingMask);
    if (next == gRingTail) {
        ++gDroppedBytes;
        return;
    }
    gByteRing[gRingHead] = byte;
    gRingHead = next;
}

/*
 * Reads the oldest queued byte and advances the application's read
 * position. Returns false when the queue is empty or the output is null.
 */
static bool popMidiByte(uint8_t *byte) {
    if ((byte == 0) || (gRingTail == gRingHead)) {
        return false;
    }
    *byte = gByteRing[gRingTail];
    gRingTail = static_cast<uint16_t>((gRingTail + 1U) & kRingMask);
    return true;
}

/*
 * Requests the next one-byte receive into the persistent interrupt buffer.
 */
static void armOneByteReceive(XUartPs *uart) {
    while (XUartPs_Recv(uart, &gInterruptByte, 1U) == 1U) {
        pushInterruptByte(gInterruptByte);
    }
}

/*
 * Queues a completed byte or records a UART receive error, then
 * requests the next byte. The application processes the queued messages.
 */
static void midiUartHandler(
    void *callbackReference,
    u32 event,
    u32 eventData) {
    XUartPs *uart = static_cast<XUartPs *>(callbackReference);
    bool receiveFinished =
        (event == XUARTPS_EVENT_RECV_DATA) ||
        (event == XUARTPS_EVENT_RECV_TOUT) ||
        (event == XUARTPS_EVENT_RECV_ERROR);
    bool receiveError = (event == XUARTPS_EVENT_RECV_ERROR);
#if defined(XUARTPS_EVENT_RECV_ORERR)
    receiveFinished = receiveFinished || (event == XUARTPS_EVENT_RECV_ORERR);
    receiveError = receiveError || (event == XUARTPS_EVENT_RECV_ORERR);
#endif
#if defined(XUARTPS_EVENT_PARE_FRAME_BRKE)
    receiveFinished = receiveFinished ||
        (event == XUARTPS_EVENT_PARE_FRAME_BRKE);
    receiveError = receiveError ||
        (event == XUARTPS_EVENT_PARE_FRAME_BRKE);
#endif
    if (receiveFinished) {
        if (!receiveError && (eventData > 0U)) {
            pushInterruptByte(gInterruptByte);
        }
        if (receiveError) {
            ++gReceiveErrors;
        }
        armOneByteReceive(uart);
    }
}

/*
 * Selects note-on, note-off, pitch bend, CC120 and CC123 messages
 * for the FPGA note and control interface.
 */
static bool isPlRelevantMessage(const MidiMessage &message) {
    const uint8_t type = static_cast<uint8_t>(message.status & 0xF0U);
    return type == 0x80U || type == 0x90U || type == 0xE0U ||
           (type == 0xB0U && (message.data1 == 120U || message.data1 == 123U));
}

/*
 * Prints note and stop-control messages when MIDI event logging is enabled.
 */
static void logMessage(const MidiMessage &message) {
#if SYNTH_MIDI_LOG_EVENTS
    const uint8_t type = static_cast<uint8_t>(message.status & 0xF0U);
    if ((type == 0x80U) || (type == 0x90U)) {
        const bool noteOn = (type == 0x90U) && (message.data2 != 0U);
        xil_printf("MIDI %s ch=%u note=%u velocity=%u\r\n",
                   noteOn ? "ON " : "OFF",
                   static_cast<unsigned int>((message.status & 0x0FU) + 1U),
                   static_cast<unsigned int>(message.data1),
                   static_cast<unsigned int>(message.data2));
    } else if ((type == 0xB0U) &&
               ((message.data1 == 120U) || (message.data1 == 123U))) {
        xil_printf("MIDI ALL-OFF ch=%u controller=%u\r\n",
                   static_cast<unsigned int>((message.status & 0x0FU) + 1U),
                   static_cast<unsigned int>(message.data1));
    }
#else
    (void)message;
#endif
}

}

/*
 * Resets receive state, configures the UART and connects its interrupt
 * handler using the Vitis platform configuration. Reception begins after
 * all initialization calls succeed.
 */
bool synthMidiInitialize() {
    gMidiReady = false;
    gRingHead = gRingTail = 0U;
    gDroppedBytes = gReceiveErrors = 0U;
    gReportedDroppedBytes = gReportedReceiveErrors = 0U;
    gParser.reset();
    gMorphInput.reset();

    XUartPs_Config *config = XUartPs_LookupConfig(SYNTH_MIDI_UART_LOOKUP_KEY);
    if (config == 0) {
        xil_printf("MIDI: UART1 configuration was not found.\r\n");
        return false;
    }
    int status = XUartPs_CfgInitialize(&gMidiUart, config, config->BaseAddress);
    if (status != XST_SUCCESS) {
        xil_printf("MIDI: UART1 initialization failed: %d\r\n", status);
        return false;
    }
    status = XUartPs_SelfTest(&gMidiUart);
    if (status != XST_SUCCESS) {
        xil_printf("MIDI: UART1 self-test failed: %d\r\n", status);
        return false;
    }

    XUartPsFormat format;
    format.BaudRate = SYNTH_MIDI_BAUD_RATE;
    format.DataBits = XUARTPS_FORMAT_8_BITS;
    format.Parity = XUARTPS_FORMAT_NO_PARITY;
    format.StopBits = XUARTPS_FORMAT_1_STOP_BIT;
    status = XUartPs_SetDataFormat(&gMidiUart, &format);
    if (status != XST_SUCCESS) {
        xil_printf("MIDI: UART1 rejected 31,250-baud 8-N-1: %d\r\n", status);
        return false;
    }
    XUartPs_SetOperMode(&gMidiUart, XUARTPS_OPER_MODE_NORMAL);
    XUartPs_SetHandler(&gMidiUart, midiUartHandler, &gMidiUart);
    status = XSetupInterruptSystem(
        &gMidiUart,
        reinterpret_cast<void *>(&XUartPs_InterruptHandler),
        config->IntrId,
        config->IntrParent,
        XINTERRUPT_DEFAULT_PRIORITY);
    if (status != XST_SUCCESS) {
        xil_printf("MIDI: UART1 interrupt connection failed: %d\r\n", status);
        return false;
    }

    XUartPs_SetFifoThreshold(&gMidiUart, 1U);
    XUartPs_SetRecvTimeout(&gMidiUart, 8U);
    const uint32_t interruptMask = XUARTPS_IXR_TOUT |
        XUARTPS_IXR_PARITY | XUARTPS_IXR_FRAMING | XUARTPS_IXR_OVER |
        XUARTPS_IXR_RXFULL | XUARTPS_IXR_RXOVR;
    XUartPs_SetInterruptMask(&gMidiUart, interruptMask);
    armOneByteReceive(&gMidiUart);

    gMidiReady = true;
    xil_printf("MIDI: PS UART1 ready at 31250 baud, 8-N-1.\r\n");
    return true;
}

/*
 * Processes recorded errors before reading queued bytes. Supported
 * voice messages are sent to the FPGA. A changed CC1 value is returned
 * as a morph target for the GUI.
 */
bool synthMidiService(uint16_t &morphPosition) {
    if (!gMidiReady) {
        return false;
    }

    if (gDroppedBytes != gReportedDroppedBytes) {
        gReportedDroppedBytes = gDroppedBytes;
        gRingTail = gRingHead;
        gParser.reset();
        synthAllSoundOff();
        xil_printf("MIDI WARNING: RX ring dropped %u byte(s); notes cleared.\r\n",
                   static_cast<unsigned int>(gReportedDroppedBytes));
    }
    if (gReceiveErrors != gReportedReceiveErrors) {
        gReportedReceiveErrors = gReceiveErrors;
        gRingTail = gRingHead;
        gParser.reset();
        synthAllSoundOff();
        xil_printf("MIDI WARNING: UART reported %u receive error(s); notes cleared.\r\n",
                   static_cast<unsigned int>(gReportedReceiveErrors));
    }

    uint8_t byte = 0U;
    MidiMessage message;
    bool morphMoved = false;
    while (popMidiByte(&byte)) {
        if (!gParser.pushByte(byte, &message)) {
            continue;
        }
        if ((message.status & 0xF0U) == 0xB0U && message.data1 == 1U) {

            if (gMorphInput.update(message.status & 0x0FU,
                                   message.data2, morphPosition)) {
                morphMoved = true;
            }
        } else if (isPlRelevantMessage(message)) {
            if (synthSendMidiEvent(message.status, message.data1, message.data2)) {
                logMessage(message);
            }
        }
    }
    return morphMoved;
}

/*
 * Returns the MIDI initialization flag.
 */
bool synthMidiReady() { return gMidiReady; }

}

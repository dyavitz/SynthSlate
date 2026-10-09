#include "synth_pl_port.h"

#include "sleep.h"
#include "synth_board_config.h"
#include "xil_io.h"
#include "xil_printf.h"

namespace synthslate {
namespace {

static const uint32_t kGpioData = 0x00U;
static const uint32_t kGpioTri = 0x04U;
static const uint32_t kGpio2Data = 0x08U;
static const uint32_t kGpio2Tri = 0x0CU;

static const uint32_t kToggleMask = 0x80000000U;
static const uint32_t kOpcodeWrite = 0U << 29;
static const uint32_t kOpcodeCommit = 1U << 29;
static const uint32_t kOpcodeMorph = 2U << 29;
static const uint32_t kFrameBMask = 1U << 17;
static const uint32_t kStatusAck = 1U << 0;
static const uint32_t kStatusBusy = 1U << 2;
static const uint32_t kStatusError = 1U << 4;
static const uint32_t kCommandTimeout = 3000000U;

static bool gInitialized = false;
static bool gWaveToggle = false;
static bool gMidiToggle = false;
static bool gAuditionOn = false;

static uint32_t waveStatus() {
    return Xil_In32(SYNTH_WAVETABLE_GPIO_BASEADDR + kGpio2Data);
}

static bool sendWaveCommand(uint32_t payload) {
    gWaveToggle = !gWaveToggle;
    const uint32_t command = payload | (gWaveToggle ? kToggleMask : 0U);
    Xil_Out32(SYNTH_WAVETABLE_GPIO_BASEADDR + kGpioData, command);

    for (uint32_t attempt = 0U; attempt < kCommandTimeout; ++attempt) {
        const uint32_t status = waveStatus();
        const bool ack = (status & kStatusAck) != 0U;
        if (ack == gWaveToggle) {
            return (status & kStatusError) == 0U;
        }
    }
    return false;
}

static void sendMidiEventWord(uint8_t status, uint8_t data1, uint8_t data2) {
    gMidiToggle = !gMidiToggle;
    const uint32_t word =
        (gMidiToggle ? kToggleMask : 0U) |
        (static_cast<uint32_t>(status) << 16) |
        (static_cast<uint32_t>(data1) << 8) |
        static_cast<uint32_t>(data2);
    Xil_Out32(SYNTH_MIDI_GPIO_BASEADDR + kGpioData, word);
    usleep(100U);
}

} // namespace

bool synthPlInitialize() {
    // Existing MIDI event GPIO: channel 1 is a 32-bit output.
    Xil_Out32(SYNTH_MIDI_GPIO_BASEADDR + kGpioTri, 0x00000000U);
    Xil_Out32(SYNTH_MIDI_GPIO_BASEADDR + kGpioData, 0x00000000U);

    // New wavetable GPIO: channel 1 command output, channel 2 status input.
    Xil_Out32(SYNTH_WAVETABLE_GPIO_BASEADDR + kGpioTri, 0x00000000U);
    Xil_Out32(SYNTH_WAVETABLE_GPIO_BASEADDR + kGpio2Tri, 0xFFFFFFFFU);
    Xil_Out32(SYNTH_WAVETABLE_GPIO_BASEADDR + kGpioData, 0x00000000U);

    gWaveToggle = false;
    gMidiToggle = false;
    gAuditionOn = false;
    usleep(1000U);

    // The reset value of the PL acknowledgement must agree with command 0.
    if ((waveStatus() & kStatusAck) != 0U) {
        xil_printf("Wavetable GPIO handshake did not reset to zero.\r\n");
        return false;
    }

    gInitialized = true;
    return true;
}

bool synthUploadFrameToPl(
    uint8_t frame,
    const int16_t *table,
    uint16_t sampleCount,
    const EnvelopeSettings *envelope,
    void *context) {
    (void)envelope; // ADSR is intentionally deferred; anti-click ramps are PL-side.
    (void)context;

    if (!gInitialized || (frame > 1U) || (table == 0) ||
        (sampleCount != kPlTableSampleCount)) {
        return false;
    }

    const uint32_t frameBits = (frame == 0U) ? 0U : kFrameBMask;

    for (uint16_t address = 0U; address < kPlTableSampleCount; ++address) {
        const uint32_t payload =
            kOpcodeWrite |
            (static_cast<uint32_t>(address & 0x07FFU) << 18) |
            frameBits |
            static_cast<uint16_t>(table[address]);
        if (!sendWaveCommand(payload)) {
            xil_printf("Wavetable write failed at sample %u, status=0x%08x\r\n",
                       address, static_cast<unsigned int>(waveStatus()));
            return false;
        }
    }

    if (!sendWaveCommand(kOpcodeCommit | frameBits)) {
        xil_printf("Wavetable frame %c commit failed, status=0x%08x\r\n",
                   (frame == 0U) ? 'A' : 'B',
                   static_cast<unsigned int>(waveStatus()));
        return false;
    }

    const uint32_t status = waveStatus();
    return ((status & (kStatusBusy | kStatusError)) == 0U);
}

bool synthSetMorphPosition(uint16_t position, void *context) {
    (void)context;
    if (!gInitialized) {
        return false;
    }
    if (!sendWaveCommand(kOpcodeMorph | position)) {
        xil_printf("Morph target failed, status=0x%08x\r\n",
                   static_cast<unsigned int>(waveStatus()));
        return false;
    }
    return true;
}

bool synthSendMidiEvent(uint8_t status, uint8_t data1, uint8_t data2) {
    if (!gInitialized) {
        return false;
    }
    sendMidiEventWord(status, data1, data2);
    return true;
}

bool synthSetAudition(bool enabled, void *context) {
    (void)context;
    if (!gInitialized) {
        return false;
    }

    if (enabled && !gAuditionOn) {
        synthSendMidiEvent(
            0x90U, SYNTH_AUDITION_NOTE, SYNTH_AUDITION_VELOCITY);
    } else if (!enabled && gAuditionOn) {
        // Do not send CC 123 here: it would also kill notes held on the real
        // MIDI keyboard. The explicit all-sound-off path still sends it.
        synthSendMidiEvent(0x80U, SYNTH_AUDITION_NOTE, 0U);
    }
    gAuditionOn = enabled;
    return true;
}

void synthAllSoundOff() {
    if (!gInitialized) {
        return;
    }
    synthSendMidiEvent(0xB0U, 120U, 0U);
    synthSendMidiEvent(0xB0U, 123U, 0U);
    gAuditionOn = false;
}

} // namespace synthslate

/*
 * Transfers waveforms, MIDI events and control settings to the FPGA.
 *
 * The processor writes commands through two memory-mapped AXI GPIO interfaces.
 * Waveform commands receive a status confirmation. MIDI events use a marker
 * bit and a fixed interval that gives the audio clock time to capture the data.
 */

#include "synth_pl_port.h"

#include "sleep.h"
#include "synth_bandlimit.h"
#include "synth_board_config.h"
#include "synth_performance.h"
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
static const uint32_t kOpcodeAdsr = 3U << 29;
static const uint32_t kFrameBMask = 1U << 17;
static const uint32_t kBeginUploadMask = 1U << 16;
static const uint32_t kStatusAck = 1U << 0;
static const uint32_t kStatusBusy = 1U << 2;
static const uint32_t kStatusError = 1U << 4;
static const uint32_t kStatusAdsr = 1U << 19;
static const uint32_t kStatusMidiControls = 1U << 20;
static const uint32_t kStatusBandlimited = 1U << 21;
static const uint32_t kStatusRenderOverrun = 1U << 22;
static const uint32_t kCommandTimeout = 3000000U;

static const uint32_t kMidiVelocityMode = 1U << 30;
static const uint32_t kMidiScaled = 1U << 29;
static const uint32_t kMidiAudition = 1U << 25;

static bool gInitialized = false;
static bool gWaveToggle = false;
static bool gMidiToggle = false;
static bool gAuditionOn = false;
static bool gAdsrSupported = false;
static bool gMidiControlsSupported = false;
static uint8_t gAdsrSent = 0U;
static uint32_t gAdsrValue[4] = {};
static BandWorkHook gWorkHook = nullptr;
static int16_t gPackedBandSamples[kBandSampleCount];

/*
 * Reads the status register on channel 2 of the waveform AXI GPIO.
 */
static uint32_t waveStatus() {
    return Xil_In32(SYNTH_WAVETABLE_GPIO_BASEADDR + kGpio2Data);
}

/*
 * Writes the command with a changed marker bit and waits until the
 * FPGA returns the same marker in its status. The payload remains constant
 * during this wait. The service callback can process MIDI between reads.
 */
static bool sendWaveCommand(uint32_t payload) {

    const uint32_t previous = waveStatus();
    if ((previous & kStatusBusy) != 0U ||
        ((previous & kStatusAck) != 0U) != gWaveToggle) {
        return false;
    }
    gWaveToggle = !gWaveToggle;
    const uint32_t command = payload | (gWaveToggle ? kToggleMask : 0U);
    Xil_Out32(SYNTH_WAVETABLE_GPIO_BASEADDR + kGpioData, command);

    for (uint32_t attempt = 0U; attempt < kCommandTimeout; ++attempt) {
        const uint32_t status = waveStatus();
        const bool ack = (status & kStatusAck) != 0U;
        if (ack == gWaveToggle) {
            return (status & kStatusError) == 0U;
        }
        if (gWorkHook && (attempt & 127U) == 127U) {
            gWorkHook();
        }
    }
    return false;
}

/*
 * Calculates envelope progress per audio sample as
 * ceil(2^32 / sample_count). At 48 kHz, each millisecond contains 48
 * samples. The requested time is limited to 1..10000 ms.
 */
static uint32_t adsrRate(uint16_t milliseconds) {
    milliseconds = milliseconds == 0U ? 1U :
        (milliseconds > kAdsrMaxMs ? kAdsrMaxMs : milliseconds);
    const uint32_t samples = static_cast<uint32_t>(milliseconds) * 48U;
    return static_cast<uint32_t>((0x100000000ULL + samples - 1U) / samples);
}

/*
 * Places status, data1 and data2 in the low 24 bits of an event word.
 */
static uint32_t midiEventWord(uint8_t status, uint8_t data1, uint8_t data2) {
    return (static_cast<uint32_t>(status) << 16) |
           (static_cast<uint32_t>(data1) << 8) | data2;
}

/*
 * Encodes the nine-bit amplitude gain with its upper bit in the
 * extra event field and its lower eight bits in data2.
 */
static uint32_t scaledNoteWord(uint8_t status, uint8_t note, uint16_t gain) {
    return kMidiScaled | (static_cast<uint32_t>(gain & 0x100U) << 16) |
           midiEventWord(status, note, static_cast<uint8_t>(gain));
}

/*
 * Changes bit 31 for each event, writes the word and waits 100 us.
 * This interval lets the audio-clock receiver recognize the marker and
 * capture the event data.
 */
static void sendMidiEventWord(uint32_t payload) {
    gMidiToggle = !gMidiToggle;
    Xil_Out32(SYNTH_MIDI_GPIO_BASEADDR + kGpioData,
              payload | (gMidiToggle ? kToggleMask : 0U));
    usleep(100U);
}

}

/*
 * Configures GPIO directions, initializes the command markers and
 * reads the FPGA feature bits before enabling transfers.
 */
bool synthPlInitialize() {
    gInitialized = false;
    gAdsrSupported = false;
    gMidiControlsSupported = false;
    gAdsrSent = 0U;

    Xil_Out32(SYNTH_MIDI_GPIO_BASEADDR + kGpioTri, 0x00000000U);
    Xil_Out32(SYNTH_MIDI_GPIO_BASEADDR + kGpioData, 0x00000000U);

    Xil_Out32(SYNTH_WAVETABLE_GPIO_BASEADDR + kGpioTri, 0x00000000U);
    Xil_Out32(SYNTH_WAVETABLE_GPIO_BASEADDR + kGpio2Tri, 0xFFFFFFFFU);
    Xil_Out32(SYNTH_WAVETABLE_GPIO_BASEADDR + kGpioData, 0x00000000U);

    gWaveToggle = false;
    gMidiToggle = false;
    gAuditionOn = false;
    usleep(1000U);

    const uint32_t status = waveStatus();
    if ((status & kStatusAck) != 0U) {
        xil_printf("Wavetable GPIO handshake did not reset to zero.\r\n");
        return false;
    }
    if ((status & kStatusBandlimited) == 0U) {
        xil_printf("This app needs the SynthSlate v1.1 band-limited bitstream.\r\n");
        return false;
    }

    gAdsrSupported = (status & kStatusAdsr) != 0U;
    gMidiControlsSupported = (status & kStatusMidiControls) != 0U;
    gInitialized = true;
    return true;
}

/*
 * Stores the callback used during table preparation and command waits.
 */
void synthPlSetWorkHook(void (*hook)()) {
    gWorkHook = hook;
}

/*
 * Returns status bit 22, which records a missed audio-render deadline.
 */
bool synthPlRenderOverrun() {
    return gInitialized && (waveStatus() & kStatusRenderOverrun) != 0U;
}

/*
 * Builds 8192 band samples, sends BEGIN and sequential writes, then
 * sends COMMIT. Each step waits for FPGA confirmation. Partial writes
 * remain in the inactive bank.
 */
bool synthUploadFrameToPl(
    uint8_t frame,
    const int16_t *table,
    uint16_t sampleCount,
    const EnvelopeSettings *envelope,
    void *context) {
    (void)envelope;
    (void)context;

    if (!gInitialized || (frame > 1U) || (table == 0) ||
        (sampleCount != kPlTableSampleCount)) {
        return false;
    }

    const uint32_t frameBits = (frame == 0U) ? 0U : kFrameBMask;
    synthBuildBandlimited(table, gPackedBandSamples, gWorkHook);
    if (!sendWaveCommand(kOpcodeCommit | kBeginUploadMask | frameBits)) {
        xil_printf("Wavetable upload start failed, status=0x%08x\r\n",
                   static_cast<unsigned int>(waveStatus()));
        return false;
    }
    for (uint16_t address = 0U; address < kBandSampleCount; ++address) {
        if (gWorkHook && (address & 31U) == 0U) {
            gWorkHook();
        }
        const uint32_t payload =
            kOpcodeWrite |
            (static_cast<uint32_t>(address) << 16) |
            static_cast<uint16_t>(gPackedBandSamples[address]);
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

/*
 * Encodes the 16-bit target in a waveform-settings command.
 */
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

/*
 * Converts times and sustain into the hardware rate/level fields.
 * Each confirmed field is cached so later calls send changed values.
 */
bool synthSetEnvelope(const EnvelopeSettings *envelope, void *context) {
    (void)context;
    if (!gInitialized || !gAdsrSupported || envelope == 0) {
        return false;
    }

    const uint32_t sustain = envelope->sustainPercent <= 100U
        ? envelope->sustainPercent : 100U;
    const uint32_t values[4] = {
        adsrRate(envelope->attackMs),
        adsrRate(envelope->decayMs),
        (sustain * 65536U + 50U) / 100U,
        adsrRate(envelope->releaseMs)
    };
    for (uint32_t index = 0U; index < 4U; ++index) {
        const uint8_t mask = static_cast<uint8_t>(1U << index);
        if ((gAdsrSent & mask) != 0U && gAdsrValue[index] == values[index]) {
            continue;
        }
        if (!sendWaveCommand(kOpcodeAdsr | (index << 27) | values[index])) {
            xil_printf("ADSR setting %u failed, status=0x%08x\r\n",
                       static_cast<unsigned int>(index),
                       static_cast<unsigned int>(waveStatus()));
            return false;
        }
        gAdsrValue[index] = values[index];
        gAdsrSent |= mask;
    }
    return true;
}

/*
 * Converts note-on velocity to gain and pitch bend to a frequency
 * ratio. The remaining messages use their status and data bytes directly.
 */
bool synthSendMidiEvent(uint8_t status, uint8_t data1, uint8_t data2) {
    if (!gInitialized) {
        return false;
    }
    const uint8_t type = status & 0xF0U;
    if (type == 0xE0U) {
        if (!gMidiControlsSupported) {
            return false;
        }
        const uint32_t ratio = midiPitchBendRatio(data1, data2);
        sendMidiEventWord(kMidiScaled | ((ratio & 0x10000U) << 8) |
                          (static_cast<uint32_t>(status) << 16) |
                          (ratio & 0xFFFFU));
    } else if (type == 0x90U && gMidiControlsSupported) {
        sendMidiEventWord(scaledNoteWord(status, data1, midiVelocityGain(data2)));
    } else {
        sendMidiEventWord(midiEventWord(status, data1, data2));
    }
    return true;
}

/*
 * Encodes the enabled flag in the dedicated MIDI event format.
 */
bool synthSetVelocityEnabled(bool enabled, void *context) {
    (void)context;
    if (!gInitialized || !gMidiControlsSupported) {
        return false;
    }
    sendMidiEventWord(kMidiVelocityMode | (enabled ? 1U : 0U));
    return true;
}

/*
 * Sends the PLAY note with its local identifier when the requested
 * state changes. The identifier allows the voice engine to apply the
 * local-note pitch and gain rules.
 */
bool synthSetAudition(bool enabled, void *context) {
    (void)context;
    if (!gInitialized) {
        return false;
    }

    if (enabled != gAuditionOn) {
        const uint8_t status = enabled ? 0x90U : 0x80U;
        if (gMidiControlsSupported) {
            sendMidiEventWord(kMidiAudition |
                scaledNoteWord(status, SYNTH_AUDITION_NOTE,
                               enabled ? kVelocityUnity : 0U));
        } else {
            sendMidiEventWord(midiEventWord(status, SYNTH_AUDITION_NOTE,
                enabled ? SYNTH_AUDITION_VELOCITY : 0U));
        }
    }
    gAuditionOn = enabled;
    return true;
}

/*
 * Sends the two global stop controls and clears the local PLAY latch.
 */
void synthAllSoundOff() {
    if (!gInitialized) {
        return;
    }
    synthSendMidiEvent(0xB0U, 120U, 0U);
    synthSendMidiEvent(0xB0U, 123U, 0U);
    gAuditionOn = false;
}

}

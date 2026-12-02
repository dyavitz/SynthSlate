/*
 * Declares the pitch-band builder and its waveform-memory layout.
 *
 * The nine cycle lengths and harmonic limits match synth_poly_pkg.vhd. Together
 * they occupy 8192 sample positions for each endpoint bank.
 */

#ifndef SYNTHSLATE_SYNTH_BANDLIMIT_H
#define SYNTHSLATE_SYNTH_BANDLIMIT_H

#include <stdint.h>

namespace synthslate {

constexpr uint16_t kBandSampleCount = 8192U;
constexpr uint8_t kBandCount = 9U;
struct BandSpec {
    uint16_t size;
    uint16_t harmonics;
};

constexpr BandSpec kBands[kBandCount] = {
    {4096,511}, {2048,255}, {1024,127}, {512,63}, {256,31},
    {128,15}, {64,7}, {32,3}, {32,1}
};

typedef void (*BandWorkHook)();

/*
 * Creates the nine playback cycles from a 2048-sample source waveform.
 * The output buffer must hold 8192 samples. During processing, the optional
 * service callback allows the application to process MIDI messages. Shared
 * working buffers require calls to run sequentially.
 */
void synthBuildBandlimited(const int16_t *source, int16_t *packed,
                          BandWorkHook service = nullptr);

}
#endif

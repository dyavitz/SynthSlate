/*
 * Converts touchscreen and MIDI controls into synthesis parameters.
 *
 * The functions map slider positions to ADSR times, velocity to amplitude gain
 * and pitch bend to a frequency ratio. MidiMorphInput records the latest wheel
 * value on each channel to identify control changes.
 */

#ifndef SYNTHSLATE_SYNTH_PERFORMANCE_H
#define SYNTHSLATE_SYNTH_PERFORMANCE_H

#include <stdint.h>

namespace synthslate {

constexpr uint16_t kAdsrMaxMs = 10000U;
constexpr uint16_t kVelocityUnity = 256U;
constexpr uint32_t kBendUnity = 65536U;

static constexpr uint16_t kAdsrTimeByPercent[101] = {
    1, 1, 1, 1, 1, 2, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 5, 5, 6,
    6, 7, 8, 8, 9, 10, 11, 12, 13, 14,
    16, 17, 19, 21, 23, 25, 28, 30, 33, 36,
    40, 44, 48, 52, 58, 63, 69, 76, 83, 91,
    100, 113, 127, 143, 161, 182, 205, 231, 261, 294,
    331, 374, 421, 475, 535, 603, 680, 767, 864, 975,
    1099, 1238, 1396, 1574, 1774, 2000, 2133, 2275, 2426, 2587,
    2759, 2943, 3139, 3347, 3570, 3807, 4060, 4330, 4618, 4926,
    5253, 5602, 5975, 6372, 6796, 7248, 7730, 8244, 8792, 9377,
    10000
};

/*
 * Converts slider percentage to an envelope time from 1..10000 ms.
 * The 25%, 50%, 75% and 100% positions select 10 ms, 100 ms, 2 s and 10 s.
 * Values above 100 use the final table entry.
 */
inline uint16_t adsrTimeFromPercent(uint8_t percent) {
    return kAdsrTimeByPercent[percent <= 100U ? percent : 100U];
}

/*
 * Finds the slider percentage whose table entry is closest to the
 * supplied time. This positions the thumb consistently with the displayed value.
 */
inline uint8_t adsrPercentFromTime(uint16_t timeMs) {
    uint8_t low = 0U;
    uint8_t high = 100U;
    while (low < high) {
        const uint8_t middle = static_cast<uint8_t>((low + high) / 2U);
        if (kAdsrTimeByPercent[middle] < timeMs) {
            low = middle + 1U;
        } else {
            high = middle;
        }
    }
    if (low != 0U && kAdsrTimeByPercent[low] >= timeMs &&
        timeMs - kAdsrTimeByPercent[low - 1U] <
            kAdsrTimeByPercent[low] - timeMs) {
        --low;
    }
    return low;
}

/*
 * Maps MIDI velocity to a gain with eight fractional bits, where 256
 * represents full amplitude. Velocities 1, 64 and 127 give approximately
 * 10%, 44% and 100% amplitude. Velocity zero returns zero for Note Off handling.
 */
inline uint16_t midiVelocityGain(uint8_t velocity) {
    if (velocity == 0U) {
        return 0U;
    }
    const uint32_t position = velocity < 127U ? velocity - 1U : 126U;

    const uint32_t curve = position * (126U + position);
    return static_cast<uint16_t>(
        26U + ((kVelocityUnity - 26U) * curve + 15876U) / 31752U);
}

static constexpr uint32_t kBendRatioByStep[65] = {
    58386, 58597, 58809, 59022, 59235, 59449, 59664, 59880,
    60097, 60314, 60532, 60751, 60971, 61191, 61413, 61635,
    61858, 62081, 62306, 62531, 62757, 62984, 63212, 63441,
    63670, 63901, 64132, 64364, 64596, 64830, 65065, 65300,
    65536, 65773, 66011, 66250, 66489, 66730, 66971, 67213,
    67456, 67700, 67945, 68191, 68438, 68685, 68933, 69183,
    69433, 69684, 69936, 70189, 70443, 70698, 70953, 71210,
    71468, 71726, 71985, 72246, 72507, 72769, 73032, 73297,
    73562
};

/*
 * Converts the two MIDI bend bytes to a frequency ratio over +/-2
 * semitones. The result has sixteen fractional bits. The center value 8192
 * produces a ratio of 65536, representing the original pitch.
 */
inline uint32_t midiPitchBendRatio(uint8_t lsb, uint8_t msb) {
    const uint32_t raw = (static_cast<uint32_t>(msb & 0x7FU) << 7) |
                         (lsb & 0x7FU);
    const bool upper = raw >= 8192U;
    const uint32_t span = upper ? 8191U : 8192U;
    const uint32_t steps = (upper ? raw - 8192U : raw) * 32U;
    const uint32_t index = (upper ? 32U : 0U) + steps / span;
    const uint32_t fraction = steps % span;
    const uint32_t first = kBendRatioByStep[index];
    if (fraction == 0U) {
        return first;
    }
    return first + ((kBendRatioByStep[index + 1U] - first) * fraction +
                    span / 2U) / span;
}

class MidiMorphInput {
public:

    /*
     * Initializes the saved wheel value for each MIDI channel.
     */
    MidiMorphInput() { reset(); }

    /*
     * Clears the remembered positions so the next CC1 value on each
     * channel is recognized as a change.
     */
    void reset() {
        for (uint8_t &value : lastValue_) {
            value = 0xFFU;
        }
    }

    /*
     * Records a seven-bit CC1 value for a MIDI channel. Returns true and
     * writes position when the value changes. The full input range 0..127 maps
     * to morph positions 0..65535.
     */
    bool update(uint8_t channel, uint8_t value, uint16_t &position) {
        value &= 0x7FU;
        uint8_t &last = lastValue_[channel & 0x0FU];
        if (last == value) {
            return false;
        }
        last = value;
        position = static_cast<uint16_t>(
            (static_cast<uint32_t>(value) * 65535U + 63U) / 127U);
        return true;
    }

private:
    uint8_t lastValue_[16];
};

}

#endif

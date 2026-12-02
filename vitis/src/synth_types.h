/*
 * Defines the envelope settings exchanged by the GUI and FPGA adapter.
 *
 * Attack, decay and release are measured in milliseconds. Sustain is an
 * amplitude percentage.
 */

#ifndef SYNTHSLATE_SYNTH_TYPES_H
#define SYNTHSLATE_SYNTH_TYPES_H

#include <stdint.h>

namespace synthslate {

struct EnvelopeSettings {
    uint16_t attackMs;
    uint16_t decayMs;
    uint8_t sustainPercent;
    uint16_t releaseMs;
};

}

#endif

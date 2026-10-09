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

} // namespace synthslate

#endif // SYNTHSLATE_SYNTH_TYPES_H

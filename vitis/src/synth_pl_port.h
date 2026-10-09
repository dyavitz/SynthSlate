#ifndef SYNTHSLATE_SYNTH_PL_PORT_H
#define SYNTHSLATE_SYNTH_PL_PORT_H

#include <stdint.h>

#include "synth_types.h"
#include "synth_waveform.h"

namespace synthslate {

// Initializes the two AXI GPIO blocks and forces the synth to a known silent
// state. Call this before enabling the GUI.
bool synthPlInitialize();

// Uploads one processed endpoint (0=A, 1=B), waits for every write
// acknowledgement, then waits for that endpoint's safe bank commit.
bool synthUploadFrameToPl(
    uint8_t frame,
    const int16_t *table,
    uint16_t sampleCount,
    const EnvelopeSettings *envelope,
    void *context);

// Sends only a 16-bit interpolation target. The PL slews its current
// coefficient toward this value at sample_tick; no waveform RAM is rewritten.
bool synthSetMorphPosition(uint16_t position, void *context);

// Sends one already parsed MIDI channel event over the existing 32-bit
// toggle-word AXI GPIO. Both hardware MIDI and the PLAY button use this one
// function so they cannot lose synchronization with the PL receiver.
bool synthSendMidiEvent(uint8_t status, uint8_t data1, uint8_t data2);

// On-screen MIDI-free audition. The PL still uses its existing note allocator;
// the PS simply injects a fixed note-on/note-off through its AXI GPIO.
bool synthSetAudition(bool enabled, void *context);

// Sends MIDI CC 120 and 123 through the existing event path.
void synthAllSoundOff();

} // namespace synthslate

#endif // SYNTHSLATE_SYNTH_PL_PORT_H

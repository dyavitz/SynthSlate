#ifndef SYNTHSLATE_SYNTH_MIDI_PARSER_H
#define SYNTHSLATE_SYNTH_MIDI_PARSER_H

#include <stdint.h>

namespace synthslate {

struct MidiMessage {
    uint8_t status;
    uint8_t data1;
    uint8_t data2;
};

class MidiStreamParser {
public:
    MidiStreamParser();
    void reset();
    bool pushByte(uint8_t byte, MidiMessage *message);

private:
    uint8_t runningStatus_;
    uint8_t data_[2];
    uint8_t dataCount_;
};

} // namespace synthslate

#endif

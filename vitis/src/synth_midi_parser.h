/*
 * Declares the byte-by-byte MIDI channel-message parser.
 *
 * MidiMessage contains a status byte and up to two data bytes. MidiStreamParser
 * records partially received messages until all their data bytes have arrived.
 */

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

    /*
     * Initializes the parser with an empty message and running-status state.
     */
    MidiStreamParser();

    /*
     * Clears the saved status and partial message data. Subsequent data
     * bytes are interpreted after a new channel-status byte arrives.
     */
    void reset();

    /*
     * Adds one byte to the current message. Returns true when a complete
     * channel message has been written to message. Running status allows later
     * messages to reuse the last status byte. Real-time bytes leave partial
     * messages intact, and system messages clear running status.
     */
    bool pushByte(uint8_t byte, MidiMessage *message);

private:
    uint8_t runningStatus_;
    uint8_t data_[2];
    uint8_t dataCount_;
};

}

#endif

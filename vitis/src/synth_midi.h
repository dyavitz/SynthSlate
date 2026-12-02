/*
 * Declares MIDI receiver initialization and message processing.
 *
 * UART1 receives bytes through interrupts. The application calls synthMidiService
 * to process queued messages and obtain changed modulation-wheel positions.
 */

#ifndef SYNTHSLATE_SYNTH_MIDI_H
#define SYNTHSLATE_SYNTH_MIDI_H

#include <stdint.h>

namespace synthslate {

/*
 * Initializes PS UART1 at 31250 baud, 8 data bits, no parity and one
 * stop bit. Resets the byte queue and parser, connects the interrupt handler
 * and starts reception. Returns true when initialization succeeds.
 */
bool synthMidiInitialize();

/*
 * Processes bytes from the receive queue and sends supported voice
 * events to the FPGA. Returns true when a changed CC1 value has been stored
 * in morphPosition. Receive errors reset the parser and clear sounding notes.
 */
bool synthMidiService(uint16_t &morphPosition);

/*
 * Returns the result of MIDI receiver initialization.
 */
bool synthMidiReady();

}

#endif

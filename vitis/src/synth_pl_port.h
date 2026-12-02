/*
 * Declares the processor interface to the FPGA audio engine.
 *
 * These functions upload waveforms and send note, morph, envelope and velocity
 * changes. The GUI and MIDI receiver call this interface for hardware operations.
 */

#ifndef SYNTHSLATE_SYNTH_PL_PORT_H
#define SYNTHSLATE_SYNTH_PL_PORT_H

#include <stdint.h>

#include "synth_types.h"
#include "synth_waveform.h"

namespace synthslate {

/*
 * Initializes the two AXI GPIO interfaces and the command marker state.
 * Reads the FPGA status bits to confirm support for the waveform format.
 * Returns true when the interface is ready for waveform and control commands.
 */
bool synthPlInitialize();

/*
 * Registers a callback that runs during waveform preparation and
 * while waiting for FPGA confirmation. The application uses this callback
 * to send MIDI notes and bends and collect pending modulation-wheel changes.
 */
void synthPlSetWorkHook(void (*hook)());

/*
 * Reports whether the FPGA recorded an audio frame exceeding its
 * calculation deadline. The flag remains set until the FPGA is reset.
 */
bool synthPlRenderOverrun();

/*
 * Builds the pitch-dependent cycles from a 2048-sample endpoint and
 * uploads them to endpoint 0 (A) or 1 (B). Waits for each write confirmation
 * and the final playing-bank change. Returns true when the transfer completes.
 */
bool synthUploadFrameToPl(
    uint8_t frame,
    const int16_t *table,
    uint16_t sampleCount,
    const EnvelopeSettings *envelope,
    void *context);

/*
 * Sends a morph target from 0..65535. The FPGA gradually moves its
 * current coefficient toward the target. Returns true when the FPGA confirms
 * the command.
 */
bool synthSetMorphPosition(uint16_t position, void *context);

/*
 * Sends changed ADSR settings to the FPGA. Time values are limited to
 * 1..10000 ms and sustain to 0..100 percent. Returns true when all required
 * parameter commands have been confirmed.
 */
bool synthSetEnvelope(const EnvelopeSettings *envelope, void *context);

/*
 * Writes a parsed MIDI message to the FPGA event register. Note
 * velocity is converted to amplitude gain, and pitch bend to a frequency
 * ratio. Returns true after the event has been written and held for capture.
 */
bool synthSendMidiEvent(uint8_t status, uint8_t data1, uint8_t data2);

/*
 * Enables or bypasses MIDI velocity response for the sounding voices.
 * The FPGA applies the amplitude change gradually. Returns true when the
 * interface supports the control and the event has been sent.
 */
bool synthSetVelocityEnabled(bool enabled, void *context);

/*
 * Starts or stops the fixed note used by PLAY. The local note has a
 * separate identifier from keyboard notes. A repeated request for the current
 * state succeeds without sending another event.
 */
bool synthSetAudition(bool enabled, void *context);

/*
 * Sends MIDI All Sound Off (CC120) and All Notes Off (CC123) on
 * channel zero, then clears the software PLAY state. The FPGA applies
 * these commands to all sounding voices.
 */
void synthAllSoundOff();

}

#endif

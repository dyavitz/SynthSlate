/*
 * Declares the application clock and SPI divider selection helpers.
 * Display refresh and touch polling use elapsed time independently of MIDI.
 */

#ifndef SYNTHSLATE_SYNTH_RUNTIME_H
#define SYNTHSLATE_SYNTH_RUNTIME_H

#include <stdint.h>

namespace synthslate {

/*
 * Returns elapsed microseconds from the platform timer. The 32-bit value
 * wraps after about 71 minutes. Unsigned subtraction measures short intervals
 * across that wrap.
 */
uint32_t synthMicros();

/*
 * Selects the fastest PS SPI divider whose clock does not exceed maximumHz.
 * The result uses the driver's prescaler encoding, 1..7 for /4../256.
 * Returns zero when the input clock is unknown or no divider meets the limit.
 */
uint8_t synthSpiPrescaler(uint32_t referenceHz, uint32_t maximumHz);

}

#endif

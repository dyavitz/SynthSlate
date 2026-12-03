/*
 * Reads the standalone timer and selects SPI rates from the platform clock.
 * The same divider calculation is used when switching between LCD and touch.
 */

#include "synth_runtime.h"

#if defined(SDT)
#include "xiltimer.h"
#else
#include "xtime_l.h"
#endif

namespace synthslate {

/*
 * Splitting whole seconds from the remainder avoids overflowing the
 * multiplication after the timer has been running for several hours.
 */
uint32_t synthMicros() {
    XTime ticks;
    XTime_GetTime(&ticks);
    const uint64_t frequency = (COUNTS_PER_SECOND);
    return static_cast<uint32_t>(
        (ticks / frequency) * 1000000ULL +
        ((ticks % frequency) * 1000000ULL) / frequency);
}

uint8_t synthSpiPrescaler(uint32_t referenceHz, uint32_t maximumHz) {
    if (referenceHz == 0U || maximumHz == 0U) {
        return 0U;
    }
    for (uint8_t setting = 1U; setting <= 7U; ++setting) {
        const uint32_t divisor = 1U << (setting + 1U);
        if (referenceHz <= static_cast<uint64_t>(maximumHz) * divisor) {
            return setting;
        }
    }
    return 0U;
}

}

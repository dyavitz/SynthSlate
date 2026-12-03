/*
 * Declares XPT2046 touch sampling and calibration access.
 *
 * The controller shares PS SPI0 with the display. Its active-low PENIRQ output
 * indicates stylus contact, and SPI conversions provide raw X/Y coordinates.
 */

#ifndef SYNTHSLATE_XPT2046_TOUCH_H
#define SYNTHSLATE_XPT2046_TOUCH_H

#include <stdint.h>

#include "xgpiops.h"
#include "xspips.h"

#include "synth_touch_port.h"

namespace synthslate {

struct RawTouchPoint {
    uint16_t x;
    uint16_t y;
};

/*
 * Attaches the initialized SPI/GPIO instances and configures PENIRQ
 * as an input. Resets contact tracking and sends initial ADC conversions.
 * Returns true when setup transfers succeed.
 */
bool synthTouchInitialize(XSpiPs *spi, XGpioPs *gpio);

/*
 * Returns true while the active-low PENIRQ input indicates contact.
 */
bool synthTouchIsPressed();

/*
 * Collects seven X/Y pairs and returns the median of each coordinate.
 * An initial pair is discarded after selecting the ADC. Returns true when
 * contact is present and the SPI transfers succeed. Restores the display SPI
 * settings and leaves both chip selects inactive after sampling.
 */
bool synthTouchReadRaw(RawTouchPoint *point);

/*
 * Copies the coordinate mapping used by future touch reads.
 */
void synthTouchSetCalibration(const TouchCalibration &calibration);

/*
 * Returns a reference to the coordinate mapping currently used by the driver.
 */
const TouchCalibration &synthTouchCalibration();

}

#endif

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

// Uses the same PS SPI0 instance as the LCD. The driver restores LCD SS0 and
// its /8 clock before returning from every call.
bool synthTouchInitialize(XSpiPs *spi, XGpioPs *gpio);
bool synthTouchIsPressed();
bool synthTouchReadRaw(RawTouchPoint *point);
void synthTouchSetCalibration(const TouchCalibration &calibration);
const TouchCalibration &synthTouchCalibration();

} // namespace synthslate

#endif // SYNTHSLATE_XPT2046_TOUCH_H

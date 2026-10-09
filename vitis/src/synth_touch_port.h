#ifndef SYNTHSLATE_SYNTH_TOUCH_PORT_H
#define SYNTHSLATE_SYNTH_TOUCH_PORT_H

#include <stdint.h>

namespace synthslate {

struct TouchPoint {
    int16_t x;
    int16_t y;
    bool pressed;
};

struct TouchCalibration {
    uint16_t rawXMin;
    uint16_t rawXMax;
    uint16_t rawYMin;
    uint16_t rawYMax;
    bool swapAxes;
    bool invertX;
    bool invertY;
};

// Converts raw touch-controller coordinates to the landscape GUI space.
bool mapRawTouch(
    uint16_t rawX,
    uint16_t rawY,
    bool pressed,
    const TouchCalibration &calibration,
    TouchPoint *point);

// The generic file includes a weak no-touch fallback; xpt2046_touch.cpp in
// this package supplies the strong hardware implementation.
bool synthTouchRead(TouchPoint *point);

} // namespace synthslate

#endif // SYNTHSLATE_SYNTH_TOUCH_PORT_H

/*
 * Defines touch events and the calibration used to position them on screen.
 *
 * TouchPoint contains pixel coordinates and contact state. TouchCalibration
 * contains ADC limits, axis orientation and inversion settings for the
 * 480 by 320 landscape display.
 */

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

/*
 * Converts ADC readings to x=0..479 and y=0..319 using the calibration
 * limits, axis swap and inversion settings. Coordinates are clamped to the
 * calibrated range. Returns true when the limits and output pointer are valid.
 */
bool mapRawTouch(
    uint16_t rawX,
    uint16_t rawY,
    bool pressed,
    const TouchCalibration &calibration,
    TouchPoint *point);

/*
 * Writes a calibrated touch event into point and returns true when
 * an event is available. point->pressed indicates stylus contact. The XPT2046
 * implementation includes position filtering and release debounce. The weak
 * fallback reports a released event.
 */
bool synthTouchRead(TouchPoint *point);

}

#endif

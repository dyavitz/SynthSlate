#include "synth_touch_port.h"

namespace synthslate {
namespace {

static uint16_t clampRaw(uint16_t value, uint16_t low, uint16_t high) {
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

static int16_t scaleRaw(
    uint16_t value,
    uint16_t low,
    uint16_t high,
    int16_t screenMaximum) {
    value = clampRaw(value, low, high);
    return static_cast<int16_t>(
        (static_cast<uint32_t>(value - low) * screenMaximum) /
        static_cast<uint32_t>(high - low));
}

} // namespace

bool mapRawTouch(
    uint16_t rawX,
    uint16_t rawY,
    bool pressed,
    const TouchCalibration &calibration,
    TouchPoint *point) {
    if ((point == 0) ||
        (calibration.rawXMax <= calibration.rawXMin) ||
        (calibration.rawYMax <= calibration.rawYMin)) {
        return false;
    }

    uint16_t xInput = rawX;
    uint16_t yInput = rawY;
    if (calibration.swapAxes) {
        xInput = rawY;
        yInput = rawX;
    }

    int16_t x = scaleRaw(xInput, calibration.rawXMin,
                         calibration.rawXMax, 479);
    int16_t y = scaleRaw(yInput, calibration.rawYMin,
                         calibration.rawYMax, 319);
    if (calibration.invertX) {
        x = static_cast<int16_t>(479 - x);
    }
    if (calibration.invertY) {
        y = static_cast<int16_t>(319 - y);
    }

    point->x = x;
    point->y = y;
    point->pressed = pressed;
    return true;
}

bool __attribute__((weak)) synthTouchRead(TouchPoint *point) {
    if (point == 0) {
        return false;
    }

    // Safe display-only behavior until an XPT2046 (or other controller)
    // backend replaces this weak symbol.
    point->x = 0;
    point->y = 0;
    point->pressed = false;
    return true;
}

} // namespace synthslate

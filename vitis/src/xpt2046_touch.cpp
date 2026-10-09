#include "xpt2046_touch.h"

#include "synth_board_config.h"
#include "xstatus.h"

namespace synthslate {
namespace {

static XSpiPs *gSpi = 0;
static XGpioPs *gGpio = 0;
static TouchCalibration gCalibration = {
    SYNTH_TOUCH_RAW_X_MIN,
    SYNTH_TOUCH_RAW_X_MAX,
    SYNTH_TOUCH_RAW_Y_MIN,
    SYNTH_TOUCH_RAW_Y_MAX,
    SYNTH_TOUCH_SWAP_AXES,
    SYNTH_TOUCH_INVERT_X,
    SYNTH_TOUCH_INVERT_Y
};
static int16_t gLastX = 0;
static int16_t gLastY = 0;
static bool gContactActive = false;
static uint8_t gReleasedPolls = 0U;
static int16_t gHistoryX[3] = {0, 0, 0};
static int16_t gHistoryY[3] = {0, 0, 0};
static uint8_t gHistoryCount = 0U;
static int16_t gMostRecentAcceptedX = 0;
static int16_t gMostRecentAcceptedY = 0;
static bool gJumpPending = false;
static int16_t gPendingJumpX = 0;
static int16_t gPendingJumpY = 0;

// XPT2046/TSC2046 differential 12-bit conversions, power-down between reads
// so PENIRQ is enabled again. They are SPI mode 0 commands.
static const uint8_t kReadX = 0xD0U;
static const uint8_t kReadY = 0x90U;
static const uint8_t kMedianSamples = 7U;

static void selectTouch() {
    XSpiPs_SetClkPrescaler(gSpi, XSPIPS_CLK_PRESCALE_64);
    XSpiPs_SetSlaveSelect(gSpi, SYNTH_TOUCH_SPI_SELECT);
}

static void restoreDisplay() {
    XSpiPs_SetSlaveSelect(gSpi, SYNTH_DISPLAY_SPI_SELECT);
    XSpiPs_SetClkPrescaler(gSpi, XSPIPS_CLK_PRESCALE_8);
}

static bool transferCoordinate(uint8_t command, uint16_t *value) {
    uint8_t tx[3] = {command, 0U, 0U};
    uint8_t rx[3] = {0U, 0U, 0U};
    if ((value == 0) ||
        (XSpiPs_PolledTransfer(gSpi, tx, rx, 3U) != XST_SUCCESS)) {
        return false;
    }

    *value = static_cast<uint16_t>(
        ((static_cast<uint16_t>(rx[1]) << 8) | rx[2]) >> 3) & 0x0FFFU;
    return true;
}

static void sortSmall(uint16_t values[kMedianSamples]) {
    for (uint8_t i = 1U; i < kMedianSamples; ++i) {
        const uint16_t held = values[i];
        uint8_t j = i;
        while ((j > 0U) && (values[j - 1U] > held)) {
            values[j] = values[j - 1U];
            --j;
        }
        values[j] = held;
    }
}

static int16_t absolute16(int16_t value) {
    return (value < 0) ? static_cast<int16_t>(-value) : value;
}

static int16_t medianOfThree(int16_t a, int16_t b, int16_t c) {
    if (a > b) {
        const int16_t held = a;
        a = b;
        b = held;
    }
    if (b > c) {
        const int16_t held = b;
        b = c;
        c = held;
    }
    if (a > b) {
        b = a;
    }
    return b;
}

static void resetMotionFilter(int16_t x, int16_t y) {
    gHistoryX[0] = x;
    gHistoryY[0] = y;
    gHistoryCount = 1U;
    gMostRecentAcceptedX = x;
    gMostRecentAcceptedY = y;
    gJumpPending = false;
    gLastX = x;
    gLastY = y;
}

static void pushMotionSample(int16_t x, int16_t y) {
    if (gHistoryCount < 3U) {
        gHistoryX[gHistoryCount] = x;
        gHistoryY[gHistoryCount] = y;
        ++gHistoryCount;
    } else {
        gHistoryX[0] = gHistoryX[1];
        gHistoryX[1] = gHistoryX[2];
        gHistoryX[2] = x;
        gHistoryY[0] = gHistoryY[1];
        gHistoryY[1] = gHistoryY[2];
        gHistoryY[2] = y;
    }
    gMostRecentAcceptedX = x;
    gMostRecentAcceptedY = y;

    if (gHistoryCount == 1U) {
        gLastX = gHistoryX[0];
        gLastY = gHistoryY[0];
    } else if (gHistoryCount == 2U) {
        gLastX = static_cast<int16_t>(
            (static_cast<int32_t>(gHistoryX[0]) + gHistoryX[1]) / 2);
        gLastY = static_cast<int16_t>(
            (static_cast<int32_t>(gHistoryY[0]) + gHistoryY[1]) / 2);
    } else {
        gLastX = medianOfThree(gHistoryX[0], gHistoryX[1], gHistoryX[2]);
        gLastY = medianOfThree(gHistoryY[0], gHistoryY[1], gHistoryY[2]);
    }
}

static void filterMappedPoint(const TouchPoint &candidate, TouchPoint *point) {
    if (!gContactActive || (gHistoryCount == 0U)) {
        resetMotionFilter(candidate.x, candidate.y);
    } else {
        const int16_t dx = absolute16(static_cast<int16_t>(
            candidate.x - gMostRecentAcceptedX));
        const int16_t dy = absolute16(static_cast<int16_t>(
            candidate.y - gMostRecentAcceptedY));
        const bool implausible =
            (dx > SYNTH_TOUCH_MAX_JUMP_X_PIXELS) ||
            (dy > SYNTH_TOUCH_MAX_JUMP_Y_PIXELS);

        if (implausible) {
            const bool confirmsPending = gJumpPending &&
                (absolute16(static_cast<int16_t>(candidate.x - gPendingJumpX)) <=
                 SYNTH_TOUCH_JUMP_CONFIRM_PIXELS) &&
                (absolute16(static_cast<int16_t>(candidate.y - gPendingJumpY)) <=
                 SYNTH_TOUCH_JUMP_CONFIRM_PIXELS);
            if (confirmsPending) {
                // Two nearby readings at the new location represent a real
                // fast move. Reset history so the old cluster cannot pull the
                // accepted coordinate back toward the glitch boundary.
                resetMotionFilter(candidate.x, candidate.y);
            } else {
                // Hold one suspicious sample. Most XPT2046 spikes immediately
                // return to the old path and therefore never reach the GUI.
                gJumpPending = true;
                gPendingJumpX = candidate.x;
                gPendingJumpY = candidate.y;
            }
        } else {
            gJumpPending = false;
            pushMotionSample(candidate.x, candidate.y);
        }
    }

    point->x = gLastX;
    point->y = gLastY;
    point->pressed = true;
}

} // namespace

bool synthTouchInitialize(XSpiPs *spi, XGpioPs *gpio) {
    if ((spi == 0) || (gpio == 0)) {
        return false;
    }
    gSpi = spi;
    gGpio = gpio;
    gContactActive = false;
    gReleasedPolls = 0U;
    gLastX = 0;
    gLastY = 0;
    gHistoryCount = 0U;
    gJumpPending = false;

    XGpioPs_SetDirectionPin(gGpio, SYNTH_TOUCH_IRQ_GPIO, 0U);
    XGpioPs_SetOutputEnablePin(gGpio, SYNTH_TOUCH_IRQ_GPIO, 0U);

    // Prime the controller with PD1=0, PD0=0 before relying on PENIRQ. Some
    // XPT2046-compatible parts do not enable pen detection until they have
    // received their first power-down conversion command.
    uint16_t ignored = 0U;
    selectTouch();
    const bool initialized =
        transferCoordinate(kReadY, &ignored) &&
        transferCoordinate(kReadX, &ignored);
    restoreDisplay();
    return initialized;
}

bool synthTouchIsPressed() {
    return (gGpio != 0) &&
           (XGpioPs_ReadPin(gGpio, SYNTH_TOUCH_IRQ_GPIO) == 0U);
}

bool synthTouchReadRaw(RawTouchPoint *point) {
    if ((point == 0) || (gSpi == 0) || !synthTouchIsPressed()) {
        return false;
    }

    uint16_t xs[kMedianSamples];
    uint16_t ys[kMedianSamples];
    uint16_t discarded = 0U;
    bool ok = true;

    selectTouch();

    // Discard one pair after changing slave/ADC channel, then median-filter
    // seven pairs. This rejects contact noise without blurring drawn edges.
    ok = transferCoordinate(kReadY, &discarded) &&
         transferCoordinate(kReadX, &discarded);
    for (uint8_t i = 0U; (i < kMedianSamples) && ok; ++i) {
        ok = transferCoordinate(kReadY, &ys[i]) &&
             transferCoordinate(kReadX, &xs[i]);
    }

    restoreDisplay();
    if (!ok) {
        return false;
    }

    sortSmall(xs);
    sortSmall(ys);
    point->x = xs[kMedianSamples / 2U];
    point->y = ys[kMedianSamples / 2U];
    return true;
}

void synthTouchSetCalibration(const TouchCalibration &calibration) {
    gCalibration = calibration;
}

const TouchCalibration &synthTouchCalibration() {
    return gCalibration;
}

// Strong replacement for the weak display-only hook in synth_touch_port.cpp.
bool synthTouchRead(TouchPoint *point) {
    if (point == 0) {
        return false;
    }

    RawTouchPoint raw;
    if (synthTouchReadRaw(&raw)) {
        TouchPoint candidate;
        if (!mapRawTouch(raw.x, raw.y, true, gCalibration, &candidate)) {
            return false;
        }
        filterMappedPoint(candidate, point);
        gContactActive = true;
        gReleasedPolls = 0U;
    } else {
        point->x = gLastX;
        point->y = gLastY;

        if (gContactActive &&
            (gReleasedPolls < SYNTH_TOUCH_RELEASE_DEBOUNCE_POLLS)) {
            ++gReleasedPolls;
        }

        if (gContactActive &&
            (gReleasedPolls < SYNTH_TOUCH_RELEASE_DEBOUNCE_POLLS)) {
            // Hold the previous point as pressed during a short IRQ dropout.
            // The next real sample resumes the same stroke and resets this
            // counter. At the normal 5 ms poll rate, 12 polls is about 60 ms.
            point->pressed = true;
        } else {
            gContactActive = false;
            gReleasedPolls = 0U;
            gHistoryCount = 0U;
            gJumpPending = false;
            point->pressed = false;
        }
    }
    return true;
}

} // namespace synthslate

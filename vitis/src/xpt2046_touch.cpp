/*
 * Reads the XPT2046 touch controller over the shared display SPI bus.
 *
 * The driver selects the touch device and its clock rate, collects coordinate
 * readings and restores the display settings. Filtering rejects isolated
 * position spikes, and release debounce keeps brief contact gaps within a stroke.
 */

#include "xpt2046_touch.h"

#include "synth_board_config.h"
#include "synth_runtime.h"
#include "xstatus.h"

namespace synthslate {
namespace {

static XSpiPs *gSpi = 0;
static uint8_t gTouchPrescaler = XSPIPS_CLK_PRESCALE_64;
static uint8_t gDisplayPrescaler = XSPIPS_CLK_PRESCALE_8;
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

static const uint8_t kReadX = 0xD0U;
static const uint8_t kReadY = 0x90U;
static const uint8_t kMedianSamples = 7U;

/*
 * Raises every chip select without changing the driver's saved device.
 */
static void deselectDevices() {
    const uint32_t base = gSpi->Config.BaseAddress;
    XSpiPs_WriteReg(base, XSPIPS_CR_OFFSET,
        XSpiPs_ReadReg(base, XSPIPS_CR_OFFSET) | XSPIPS_CR_SSCTRL_MASK);
}

/*
 * Disables SPI and raises both chip selects before changing the divider.
 * Saves the next device and leaves the bus deselected until a transfer starts.
 */
static void prepareDevice(uint8_t select, uint8_t prescaler) {
    XSpiPs_Disable(gSpi);
    deselectDevices();
    XSpiPs_SetClkPrescaler(gSpi, prescaler);
    XSpiPs_SetSlaveSelect(gSpi, select);
    deselectDevices();
}

/*
 * Prepares SPI0 SS1 at the touch controller's conversion clock rate.
 */
static void selectTouch() {
    prepareDevice(SYNTH_TOUCH_SPI_SELECT, gTouchPrescaler);
}

/*
 * Restores LCD SS0 and its clock divider for the next transfer.
 */
static void restoreDisplay() {
    prepareDevice(SYNTH_DISPLAY_SPI_SELECT, gDisplayPrescaler);
}

/*
 * Sends an ADC command and two additional bytes to clock out its
 * 12-bit result. Returns the transfer result.
 */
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

/*
 * Sorts the seven coordinate samples so the middle element can be
 * used as their median.
 */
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

/*
 * Calculates coordinate distance for the motion filter.
 */
static int16_t absolute16(int16_t value) {
    return (value < 0) ? static_cast<int16_t>(-value) : value;
}

/*
 * Selects the middle of three coordinate values to reject an isolated spike.
 */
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

/*
 * Initializes position history from the accepted point and clears
 * the pending large-movement candidate.
 */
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

/*
 * Adds a coordinate to the three-point history and updates the
 * filtered position when enough samples are available.
 */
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

/*
 * Tests a large movement against a second nearby sample before
 * accepting it. Accepted coordinates pass through the temporal median
 * and become the reported pressed position.
 */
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

                resetMotionFilter(candidate.x, candidate.y);
            } else {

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

}

/*
 * Configures PENIRQ and sends initial power-down conversions that
 * enable contact detection on the controller.
 */
bool synthTouchInitialize(XSpiPs *spi, XGpioPs *gpio) {
    if ((spi == 0) || (gpio == 0)) {
        return false;
    }
    gTouchPrescaler = synthSpiPrescaler(spi->Config.InputClockHz, SYNTH_TOUCH_SPI_MAX_HZ);
    gDisplayPrescaler = synthSpiPrescaler(spi->Config.InputClockHz, SYNTH_DISPLAY_SPI_MAX_HZ);
    if (gTouchPrescaler == 0U || gDisplayPrescaler == 0U) {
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

    uint16_t ignored = 0U;
    selectTouch();
    const bool initialized =
        transferCoordinate(kReadY, &ignored) &&
        transferCoordinate(kReadX, &ignored);
    restoreDisplay();
    return initialized;
}

/*
 * Reads the active-low PENIRQ input through the attached GPIO driver.
 */
bool synthTouchIsPressed() {
    return (gGpio != 0) &&
           (XGpioPs_ReadPin(gGpio, SYNTH_TOUCH_IRQ_GPIO) == 0U);
}

/*
 * Discards an initial coordinate pair, collects seven X/Y pairs
 * and selects each axis median. Restores the display SPI settings
 * after the conversions.
 */
bool synthTouchReadRaw(RawTouchPoint *point) {
    if ((point == 0) || (gSpi == 0) || !synthTouchIsPressed()) {
        return false;
    }

    uint16_t xs[kMedianSamples];
    uint16_t ys[kMedianSamples];
    uint16_t discarded = 0U;
    bool ok = true;

    selectTouch();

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

/*
 * Copies the calibration into the driver's coordinate-mapping structure.
 */
void synthTouchSetCalibration(const TouchCalibration &calibration) {
    gCalibration = calibration;
}

/*
 * Returns the current calibration structure by reference.
 */
const TouchCalibration &synthTouchCalibration() {
    return gCalibration;
}

/*
 * Maps and filters successful coordinate reads. During brief contact
 * gaps it reports the previous point as pressed. Reaching the release
 * count clears contact state and position history.
 */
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

}

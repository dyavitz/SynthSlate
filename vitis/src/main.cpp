#include "platform.h"
#include "sleep.h"
#include "xgpiops.h"
#include "xil_printf.h"
#include "xspips.h"
#include "xstatus.h"

#include "ILI9488_Xil.h"
#include "synth_board_config.h"
#include "synth_gui.h"
#include "synth_midi.h"
#include "synth_pl_port.h"
#include "synth_preset_store.h"
#include "synth_touch_port.h"
#include "xpt2046_touch.h"

namespace {

XSpiPs gDisplaySpi;
XGpioPs gDisplayGpio;
ILI9488 gDisplay;
synthslate::SynthGui gGui(gDisplay);

struct CalibrationSample {
    uint16_t rawX;
    uint16_t rawY;
};

static const int16_t kTargetX[4] = {40, 439, 439, 40};
static const int16_t kTargetY[4] = {40, 40, 279, 279};

int32_t absolute32(int32_t value) {
    return (value < 0) ? -value : value;
}

uint16_t clampAdc(int32_t value) {
    if (value < 0) {
        return 0U;
    }
    if (value > 4095) {
        return 4095U;
    }
    return static_cast<uint16_t>(value);
}

int initializeDisplayBus() {
    XSpiPs_Config *spiConfig =
        XSpiPs_LookupConfig(SYNTH_DISPLAY_SPI_LOOKUP_KEY);
    if (spiConfig == 0) {
        return XST_FAILURE;
    }

    int status = XSpiPs_CfgInitialize(
        &gDisplaySpi, spiConfig, spiConfig->BaseAddress);
    if (status != XST_SUCCESS) {
        return status;
    }
    status = XSpiPs_SelfTest(&gDisplaySpi);
    if (status != XST_SUCCESS) {
        return status;
    }
    status = XSpiPs_SetOptions(
        &gDisplaySpi,
        XSPIPS_MASTER_OPTION | XSPIPS_FORCE_SSELECT_OPTION);
    if (status != XST_SUCCESS) {
        return status;
    }
    XSpiPs_SetClkPrescaler(&gDisplaySpi, XSPIPS_CLK_PRESCALE_8);
    XSpiPs_SetSlaveSelect(&gDisplaySpi, SYNTH_DISPLAY_SPI_SELECT);

    XGpioPs_Config *gpioConfig =
        XGpioPs_LookupConfig(SYNTH_DISPLAY_GPIO_LOOKUP_KEY);
    if (gpioConfig == 0) {
        return XST_FAILURE;
    }
    status = XGpioPs_CfgInitialize(
        &gDisplayGpio, gpioConfig, gpioConfig->BaseAddr);
    if (status != XST_SUCCESS) {
        return status;
    }

    XGpioPs_SetDirectionPin(&gDisplayGpio, SYNTH_DISPLAY_RST_GPIO, 1U);
    XGpioPs_SetOutputEnablePin(&gDisplayGpio, SYNTH_DISPLAY_RST_GPIO, 1U);
    XGpioPs_SetDirectionPin(&gDisplayGpio, SYNTH_DISPLAY_DC_GPIO, 1U);
    XGpioPs_SetOutputEnablePin(&gDisplayGpio, SYNTH_DISPLAY_DC_GPIO, 1U);
    XGpioPs_WritePin(&gDisplayGpio, SYNTH_DISPLAY_RST_GPIO, 1U);
    XGpioPs_WritePin(&gDisplayGpio, SYNTH_DISPLAY_DC_GPIO, 1U);
    return XST_SUCCESS;
}

bool waitForTouchState(bool pressed, uint32_t milliseconds) {
    for (uint32_t elapsed = 0U; elapsed < milliseconds; elapsed += 5U) {
        if (synthslate::synthTouchIsPressed() == pressed) {
            return true;
        }
        usleep(5000U);
    }
    return false;
}

void drawCalibrationTarget(uint8_t index) {
    gDisplay.fillScreen(ILI9488_BLACK);
    gDisplay.setTextWrap(false);
    gDisplay.setTextColor(ILI9488_WHITE, ILI9488_BLACK);
    gDisplay.setTextSize(2U);
    gDisplay.setCursor(86, 145);
    gDisplay.print("TOUCH THE CROSSHAIR");
    gDisplay.drawCircle(kTargetX[index], kTargetY[index], 12, ILI9488_RED);
    gDisplay.drawFastHLine(kTargetX[index] - 18, kTargetY[index],
                           37, ILI9488_WHITE);
    gDisplay.drawFastVLine(kTargetX[index], kTargetY[index] - 18,
                           37, ILI9488_WHITE);
}

bool captureCalibrationPoint(uint8_t index, CalibrationSample *sample) {
    if (sample == 0) {
        return false;
    }
    if (!waitForTouchState(false, 3000U)) {
        xil_printf("Touch IRQ remained low before target %u.\r\n", index + 1U);
        return false;
    }

    drawCalibrationTarget(index);
    xil_printf("Touch calibration target %u at (%d,%d).\r\n",
               index + 1U, kTargetX[index], kTargetY[index]);
    if (!waitForTouchState(true, 30000U)) {
        xil_printf("Timed out waiting for calibration target %u.\r\n",
                   index + 1U);
        return false;
    }
    usleep(20000U);

    uint32_t sumX = 0U;
    uint32_t sumY = 0U;
    uint16_t accepted = 0U;
    for (uint16_t attempt = 0U; (attempt < 80U) && (accepted < 24U);
         ++attempt) {
        synthslate::RawTouchPoint raw;
        if (synthslate::synthTouchReadRaw(&raw)) {
            sumX += raw.x;
            sumY += raw.y;
            ++accepted;
        }
        usleep(2000U);
    }
    if (accepted < 8U) {
        xil_printf("Too few stable samples at target %u.\r\n", index + 1U);
        return false;
    }

    sample->rawX = static_cast<uint16_t>(sumX / accepted);
    sample->rawY = static_cast<uint16_t>(sumY / accepted);
    xil_printf("  raw=(%u,%u), samples=%u\r\n",
               sample->rawX, sample->rawY, accepted);
    if (!waitForTouchState(false, 5000U)) {
        xil_printf("Release the screen before the next target.\r\n");
        return false;
    }
    usleep(100000U);
    return true;
}

int32_t extrapolate(
    int32_t rawA,
    int32_t rawB,
    int32_t screenA,
    int32_t screenB,
    int32_t screenTarget) {
    return rawA +
        ((rawB - rawA) * (screenTarget - screenA)) /
        (screenB - screenA);
}

bool buildCalibration(
    const CalibrationSample samples[4],
    synthslate::TouchCalibration *calibration) {
    if (calibration == 0) {
        return false;
    }

    const int32_t horizontalX = absolute32(
        static_cast<int32_t>(samples[1].rawX + samples[2].rawX) -
        static_cast<int32_t>(samples[0].rawX + samples[3].rawX));
    const int32_t horizontalY = absolute32(
        static_cast<int32_t>(samples[1].rawY + samples[2].rawY) -
        static_cast<int32_t>(samples[0].rawY + samples[3].rawY));
    const bool swap = horizontalY > horizontalX;

    int32_t mappedX[4];
    int32_t mappedY[4];
    for (uint8_t i = 0U; i < 4U; ++i) {
        mappedX[i] = swap ? samples[i].rawY : samples[i].rawX;
        mappedY[i] = swap ? samples[i].rawX : samples[i].rawY;
    }

    const int32_t left = (mappedX[0] + mappedX[3]) / 2;
    const int32_t right = (mappedX[1] + mappedX[2]) / 2;
    const int32_t top = (mappedY[0] + mappedY[1]) / 2;
    const int32_t bottom = (mappedY[2] + mappedY[3]) / 2;
    if ((absolute32(right - left) < 800) ||
        (absolute32(bottom - top) < 500)) {
        return false;
    }

    const int32_t xAtZero = extrapolate(left, right, 40, 439, 0);
    const int32_t xAtMax = extrapolate(left, right, 40, 439, 479);
    const int32_t yAtZero = extrapolate(top, bottom, 40, 279, 0);
    const int32_t yAtMax = extrapolate(top, bottom, 40, 279, 319);

    calibration->rawXMin = clampAdc(
        (xAtZero < xAtMax) ? xAtZero : xAtMax);
    calibration->rawXMax = clampAdc(
        (xAtZero > xAtMax) ? xAtZero : xAtMax);
    calibration->rawYMin = clampAdc(
        (yAtZero < yAtMax) ? yAtZero : yAtMax);
    calibration->rawYMax = clampAdc(
        (yAtZero > yAtMax) ? yAtZero : yAtMax);
    calibration->swapAxes = swap;
    calibration->invertX = right < left;
    calibration->invertY = bottom < top;
    return true;
}

bool runTouchCalibration() {
#if SYNTH_TOUCH_RUN_CALIBRATION
    CalibrationSample samples[4];
    for (uint8_t i = 0U; i < 4U; ++i) {
        if (!captureCalibrationPoint(i, &samples[i])) {
            return false;
        }
    }

    synthslate::TouchCalibration calibration;
    if (!buildCalibration(samples, &calibration)) {
        xil_printf("Touch calibration geometry was not valid.\r\n");
        return false;
    }
    synthslate::synthTouchSetCalibration(calibration);
    xil_printf("Touch calibration complete:\r\n");
    xil_printf("  X_MIN=%u X_MAX=%u Y_MIN=%u Y_MAX=%u\r\n",
               calibration.rawXMin, calibration.rawXMax,
               calibration.rawYMin, calibration.rawYMax);
    xil_printf("  SWAP=%u INVERT_X=%u INVERT_Y=%u\r\n",
               calibration.swapAxes ? 1U : 0U,
               calibration.invertX ? 1U : 0U,
               calibration.invertY ? 1U : 0U);
#endif
    return true;
}

bool loadPresetFromSd(
    uint8_t slot,
    synthslate::WavetableData *wavetable,
    void *context) {
    const bool loaded = synthslate::synthPresetLoad(slot, wavetable, context);
    xil_printf("SD: %s\r\n", synthslate::synthPresetStoreMessage());
    return loaded;
}

bool savePresetToSd(
    uint8_t slot,
    const synthslate::WavetableData *wavetable,
    void *context) {
    const bool saved = synthslate::synthPresetSave(slot, wavetable, context);
    xil_printf("SD: %s\r\n", synthslate::synthPresetStoreMessage());
    return saved;
}

void printGuiStatus(const char *message, void *context) {
    (void)context;
    xil_printf("GUI: %s\r\n", message);
}

} // namespace

int main() {
    init_platform();
    xil_printf("\r\nSynthSlate draw-to-sound starting...\r\n");

    const int displayStatus = initializeDisplayBus();
    if (displayStatus != XST_SUCCESS) {
        xil_printf("Display SPI/GPIO setup failed: %d\r\n", displayStatus);
        cleanup_platform();
        return XST_FAILURE;
    }

    try {
        gDisplay.init(
            &gDisplaySpi,
            &gDisplayGpio,
            SYNTH_DISPLAY_RST_GPIO,
            SYNTH_DISPLAY_DC_GPIO);
        gDisplay.setRotation(SYNTH_DISPLAY_ROTATION);
    } catch (...) {
        xil_printf("ILI9488 initialization raised an exception.\r\n");
        cleanup_platform();
        return XST_FAILURE;
    }

    const bool touchReady =
        synthslate::synthTouchInitialize(&gDisplaySpi, &gDisplayGpio) &&
        runTouchCalibration();
    xil_printf("XPT2046 touch: %s\r\n", touchReady ? "ready" : "not ready");

    const bool plReady = synthslate::synthPlInitialize();
    xil_printf("PL wavetable path: %s\r\n", plReady ? "ready" : "not ready");
    if (plReady) {
        synthslate::synthAllSoundOff();
    }

    const bool midiReady = synthslate::synthMidiInitialize();
    xil_printf("MIDI IN (PS UART1): %s\r\n",
               midiReady ? "ready" : "not ready (PLAY still available)");

    const bool sdReady = synthslate::synthPresetStoreInitialize();
    xil_printf("Preset SD card: %s\r\n",
               sdReady ? "ready" : "not ready (GUI/audio still available)");
    xil_printf("SD: %s\r\n", synthslate::synthPresetStoreMessage());

    synthslate::GuiCallbacks callbacks = {};
    callbacks.uploadFrameToPl = synthslate::synthUploadFrameToPl;
    callbacks.setMorphOnPl = synthslate::synthSetMorphPosition;
    callbacks.auditionChanged = synthslate::synthSetAudition;
    callbacks.presetExists = synthslate::synthPresetExists;
    callbacks.presetLoad = loadPresetFromSd;
    callbacks.presetSave = savePresetToSd;
    callbacks.statusChanged = printGuiStatus;
    gGui.setCallbacks(callbacks);
    gGui.begin();
    gGui.setPlReady(plReady);

    // Upload the processed default triangle into both PL endpoints. Audio
    // remains silent until PLAY is touched because no voice is active.
    if (plReady) {
        gGui.forceApply();
    } else {
        gGui.setStatus("PL PATH FAILED - KEEP AMP MUTED");
    }
    if (!touchReady) {
        gGui.setStatus("TOUCH FAILED - CHECK MISO CS IRQ");
    }

    xil_printf("FREE/FIT are defaults; tap the two header buttons for STEP/ABS.\r\n");
    xil_printf("Release post-smooths and redraws the exact processed waveform.\r\n");
    xil_printf("The morph slider sends only a PL coefficient and previews on-screen.\r\n");
    while (true) {
        synthslate::synthMidiService();
        synthslate::TouchPoint point;
        if (touchReady && synthslate::synthTouchRead(&point)) {
            gGui.handleTouch(point.x, point.y, point.pressed);
        }
        usleep(5000U);
    }

    cleanup_platform();
    return XST_SUCCESS;
}

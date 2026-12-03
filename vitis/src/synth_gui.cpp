/*
 * Implements waveform editing and the touchscreen controls.
 *
 * The GUI records drawing strokes, displays processed waveforms and responds
 * to envelope, morph, playback and preset controls. Callback functions connect
 * these actions to the FPGA adapter and SD storage.
 */

#include "synth_gui.h"

#include <stdio.h>
#include <string.h>

#include "synth_board_config.h"
#include "synth_performance.h"
#include "synth_runtime.h"

namespace synthslate {
namespace {

static const int16_t kScreenWidth = 480;
static const int16_t kScreenHeight = 320;
static const int16_t kHeaderHeight = 32;
static const int16_t kToolButtonX = 156;
static const int16_t kToolButtonWidth = 64;
static const int16_t kSpanButtonX = 226;
static const int16_t kSpanButtonWidth = 54;
static const int16_t kVelocityButtonX = 386;
static const int16_t kVelocityButtonWidth = 86;
static const int16_t kModeButtonY = 4;
static const int16_t kModeButtonHeight = 24;

static const int16_t kWavePanelX = 8;
static const int16_t kWavePanelY = 42;
static const int16_t kWavePanelWidth = 302;
static const int16_t kWavePanelHeight = 180;
static const int16_t kWavePlotX = 12;
static const int16_t kWavePlotY = 66;
static const int16_t kWavePlotWidth = WaveformPlot::kWidth;
static const int16_t kWavePlotHeight = WaveformPlot::kHeight;
static const int16_t kFrameAX = 212;
static const int16_t kFrameBX = 260;
static const int16_t kFrameTabY = 46;
static const int16_t kFrameTabWidth = 42;
static const int16_t kFrameTabHeight = 16;

static const int16_t kAdsrPanelX = 318;
static const int16_t kAdsrPanelY = 42;
static const int16_t kAdsrPanelWidth = 154;
static const int16_t kAdsrPanelHeight = 180;
static const int16_t kSliderTop = 72;
static const int16_t kSliderBottom = 181;

static const int16_t kControlY = 235;
static const int16_t kControlHeight = 34;
static const int16_t kStatusY = 279;
static const int16_t kStatusHeight = 31;
static const int16_t kMorphTrackX = 32;
static const int16_t kMorphTrackWidth = 416;
static const int16_t kMorphTrackY = 301;

static const uint16_t kColorBackground = 0x0841;
static const uint16_t kColorHeader = 0x10A3;
static const uint16_t kColorPanel = 0x10C3;
static const uint16_t kColorPlot = 0x0020;
static const uint16_t kColorGrid = 0x2965;
static const uint16_t kColorBorder = 0x4A69;
static const uint16_t kColorButton = 0x2124;
static const uint16_t kColorText = ILI9488_WHITE;
static const uint16_t kColorMuted = 0x9CF3;
static const uint16_t kColorCyan = 0x2EDF;
static const uint16_t kColorWave = 0x07F0;
static const uint16_t kColorOrange = ILI9488_ORANGE;
static const uint16_t kColorRed = 0xF9A8;
static const uint16_t kColorGreen = ILI9488_GREEN;

/*
 * Limits a screen coordinate to the supplied inclusive bounds.
 */
static int16_t clampCoordinate(int16_t value, int16_t low, int16_t high) {
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

/*
 * Calculates the center of one ADSR slider from the layout constants.
 */
static uint16_t sliderCenterX(uint8_t index) {
    return static_cast<uint16_t>(337U + (38U * index));
}

/*
 * Tests the left/top inclusive and right/bottom exclusive rectangle bounds.
 */
static bool pointInRect(
    int16_t x,
    int16_t y,
    int16_t left,
    int16_t top,
    int16_t width,
    int16_t height) {
    return (x >= left) && (x < (left + width)) &&
           (y >= top) && (y < (top + height));
}

/*
 * Formats a slider label as milliseconds, seconds or sustain percent.
 */
static void formatEnvelopeValue(
    const EnvelopeSettings &envelope,
    uint8_t index,
    char output[10]) {
    uint16_t value = 0U;
    if (index == 0U) {
        value = envelope.attackMs;
    } else if (index == 1U) {
        value = envelope.decayMs;
    } else if (index == 2U) {
        snprintf(output, 10U, "%u%%", envelope.sustainPercent);
        return;
    } else {
        value = envelope.releaseMs;
    }

    if (value < 1000U) {
        snprintf(output, 10U, "%ums", value);
    } else {
        snprintf(output, 10U, "%u.%us", value / 1000U,
                 (value % 1000U) / 100U);
    }
}

}

/*
 * Initializes the endpoint arrays, control values and gesture-tracking fields.
 */
SynthGui::SynthGui(ILI9488 &display)
    : display_(display),
      strokePointCount_(0U),
      activeFrame_(0U),
      selectedPreset_(0U),
      morphPosition_(0U),
      drawingTool_(DRAW_TOOL_FREE),
      spanMode_(SPAN_MODE_FIT),
      begun_(false),
      wavePanelDrawn_(false),
      velocityEnabled_(true),
      envelopeSynced_(false),
      auditionEnabled_(false),
      previousPressed_(false),
      activeTarget_(TARGET_NONE),
      showMorphPreview_(false),
      morphPreviewPending_(false),
      morphIndicatorPending_(false),
      lastMorphPreviewUs_(0U),
      lastMorphIndicatorUs_(0U),
      lastTouchMorphStep_(0xFFFFU),
      lastMorphKnobX_(-1),
      lastMorphPercent_(-1),
      strokeHasPoint_(false),
      strokePreviousMorphPreview_(false),
      strokeLastX_(0),
      strokeLastY_(0) {
    memset(&callbacks_, 0, sizeof(callbacks_));
    memset(&wavetable_, 0, sizeof(wavetable_));
    memset(editWaveforms_, 0, sizeof(editWaveforms_));
    memset(previewWaveform_, 0, sizeof(previewWaveform_));
    memset(strokePoints_, 0, sizeof(strokePoints_));
    memset(presetAvailable_, 0, sizeof(presetAvailable_));
    memset(frameOrthogonal_, 0, sizeof(frameOrthogonal_));

    frameReady_[0] = true;
    frameReady_[1] = false;

    envelope_.attackMs = 20U;
    envelope_.decayMs = 250U;
    envelope_.sustainPercent = 75U;
    envelope_.releaseMs = 500U;
    envelopePositions_[0] = adsrPercentFromTime(envelope_.attackMs);
    envelopePositions_[1] = adsrPercentFromTime(envelope_.decayMs);
    envelopePositions_[2] = envelope_.sustainPercent;
    envelopePositions_[3] = adsrPercentFromTime(envelope_.releaseMs);

    makeDefaultWaveform(editWaveforms_[0]);
    conditionWaveform(editWaveforms_[0], wavetable_.frames[0]);
    downsampleTableForEditor(wavetable_.frames[0], editWaveforms_[0]);
    wavetable_.frameCount = 1U;

    strncpy(status_, "DRAW FRAME A, THEN FRAME B", sizeof(status_) - 1U);
    status_[sizeof(status_) - 1U] = '\0';
}

/*
 * Sets landscape rotation when needed, queries preset availability
 * and draws the interface.
 */
void SynthGui::begin() {
    if ((display_.width() != kScreenWidth) ||
        (display_.height() != kScreenHeight)) {
        display_.setRotation(1U);
    }

    refreshPresetAvailability();
    begun_ = true;
    drawWholeScreen();
    if (callbacks_.statusChanged != 0) {
        callbacks_.statusChanged(status_, callbacks_.context);
    }
}

/*
 * Copies the callback function pointers and their context.
 */
void SynthGui::setCallbacks(const GuiCallbacks &callbacks) {
    callbacks_ = callbacks;
}

/*
 * Stores the enabled value and redraws the button after GUI startup.
 */
void SynthGui::setVelocityState(bool enabled) {
    velocityEnabled_ = enabled;
    if (begun_) {
        drawVelocityButton();
    }
}

/*
 * Copies and terminates the status string, calls the status callback
 * and updates the footer when it is displaying messages.
 */
void SynthGui::setStatus(const char *message) {
    if (message == 0) {
        return;
    }
    strncpy(status_, message, sizeof(status_) - 1U);
    status_[sizeof(status_) - 1U] = '\0';
    if (callbacks_.statusChanged != 0) {
        callbacks_.statusChanged(status_, callbacks_.context);
    }
    if (begun_ && !morphAvailable()) {
        drawStatusArea();
    }
}

/*
 * Calls the ordered endpoint-upload routine with status reporting enabled.
 */
void SynthGui::forceApply() {
    uploadAllEndpoints(true);
}

/*
 * Records the initial control target and processes movement through
 * that target until release. A completed drawing triggers stroke processing.
 */
void SynthGui::handleTouch(int16_t x, int16_t y, bool pressed) {
    if (!begun_) {
        return;
    }

    if (pressed && !previousPressed_) {
        activeTarget_ = hitTest(x, y);
        if (activeTarget_ == TARGET_WAVEFORM) {
            beginWaveformStroke(x, y);
        } else if (activeTarget_ == TARGET_FRAME_A) {
            selectDrawFrame(0U);
        } else if (activeTarget_ == TARGET_FRAME_B) {
            selectDrawFrame(1U);
        } else if (activeTarget_ == TARGET_DRAW_TOOL) {
            toggleDrawingTool();
        } else if (activeTarget_ == TARGET_SPAN_MODE) {
            toggleSpanMode();
        } else if ((activeTarget_ >= TARGET_ATTACK) &&
                   (activeTarget_ <= TARGET_RELEASE)) {
            updateEnvelopeFromTouch(activeTarget_, y);
        } else if (activeTarget_ == TARGET_MORPH) {
            lastTouchMorphStep_ = 0xFFFFU;
            updateMorphFromTouch(x);
        } else {
            handleButton(activeTarget_);
        }
    } else if (pressed && previousPressed_) {
        if (activeTarget_ == TARGET_WAVEFORM) {
            updateWaveformStroke(x, y);
        } else if ((activeTarget_ >= TARGET_ATTACK) &&
                   (activeTarget_ <= TARGET_RELEASE)) {
            updateEnvelopeFromTouch(activeTarget_, y);
        } else if (activeTarget_ == TARGET_MORPH) {
            updateMorphFromTouch(x);
        }
    } else if (!pressed && previousPressed_) {
        if (activeTarget_ == TARGET_WAVEFORM) {
            finishWaveformStroke();
        } else if ((activeTarget_ >= TARGET_ATTACK) &&
                   (activeTarget_ <= TARGET_RELEASE)) {
            setStatus(envelopeSynced_ ? "PL ADSR UPDATED" :
                                        "PL ADSR UPDATE FAILED");
        } else if (activeTarget_ == TARGET_MORPH) {
            if (morphPreviewPending_) {
                lastMorphPreviewUs_ = synthMicros() - SYNTH_MORPH_PREVIEW_INTERVAL_US;
            }
        }
        activeTarget_ = TARGET_NONE;
    }

    previousPressed_ = pressed;
}

/*
 * Draws the panels in their screen layout order.
 */
void SynthGui::drawWholeScreen() {
    wavePanelDrawn_ = false;
    display_.fillScreen(kColorBackground);
    drawHeader();
    drawWaveformPanel();
    drawEnvelopePanel();
    drawBottomControls();
    drawStatusArea();
}

/*
 * Places the drawing-tool and span buttons beside the title.
 */
void SynthGui::drawHeader() {
    display_.fillRect(0, 0, kScreenWidth, kHeaderHeight, kColorHeader);
    display_.drawFastHLine(0, kHeaderHeight - 1, kScreenWidth, kColorCyan);
    drawText(10, 8, "SYNTHSLATE", kColorText, kColorHeader, 2U);
    drawButton(kToolButtonX, kModeButtonY, kToolButtonWidth,
               kModeButtonHeight,
               drawingTool_ == DRAW_TOOL_FREE ? "FREE" : "STEP",
               true, kColorCyan);
    drawButton(kSpanButtonX, kModeButtonY, kSpanButtonWidth,
               kModeButtonHeight,
               spanMode_ == SPAN_MODE_FIT ? "FIT" : "ABS",
               true, kColorOrange);

    drawVelocityButton();
}

/*
 * Updates the button rectangle using the enabled-state colors.
 */
void SynthGui::drawVelocityButton() {
    drawButton(kVelocityButtonX, kModeButtonY, kVelocityButtonWidth,
               kModeButtonHeight, velocityEnabled_ ? "VEL ON" : "VEL OFF",
               velocityEnabled_, kColorGreen);
}

/*
 * Draws the frame title, grid, selected trace and A/B tabs.
 */
void SynthGui::drawWaveformPanel(const char *message) {
    if (!wavePanelDrawn_) {
        plot_.invalidate();
        display_.fillRoundRect(kWavePanelX, kWavePanelY, kWavePanelWidth,
                               kWavePanelHeight, 5, kColorPanel);
        display_.drawRoundRect(kWavePanelX, kWavePanelY, kWavePanelWidth,
                               kWavePanelHeight, 5, kColorBorder);
        wavePanelDrawn_ = true;
    }
    display_.fillRect(kWavePanelX + 5, kWavePanelY + 4, 112, 14, kColorPanel);
    drawText(kWavePanelX + 7, kWavePanelY + 7,
             message != 0 ? message :
                 (showMorphPreview_ ? "MORPH PREVIEW" : "DRAW FRAME"),
             kColorText, kColorPanel, 1U);
    drawFrameTabs();

    drawWaveformPlot();
}

/*
 * Restores the plot background and amplitude/phase reference lines.
 */
void SynthGui::drawWaveformGrid() {
    plot_.invalidate();
    display_.fillRect(kWavePlotX, kWavePlotY, kWavePlotWidth,
                      kWavePlotHeight, kColorPlot);
    display_.drawRect(kWavePlotX, kWavePlotY, kWavePlotWidth,
                      kWavePlotHeight, kColorBorder);

    for (uint8_t division = 1U; division < 4U; ++division) {
        const int16_t gx = kWavePlotX +
            (static_cast<int32_t>(kWavePlotWidth - 1) * division) / 4;
        const int16_t gy = kWavePlotY +
            (static_cast<int32_t>(kWavePlotHeight - 1) * division) / 4;
        display_.drawFastVLine(gx, kWavePlotY + 1,
                               kWavePlotHeight - 2, kColorGrid);
        display_.drawFastHLine(kWavePlotX + 1, gy,
                               kWavePlotWidth - 2,
                               (division == 2U) ? kColorCyan : kColorGrid);
    }
}

/*
 * Completes panel redraws while the LCD callback continues servicing MIDI.
 */
void SynthGui::drawWaveformPlot() {
    renderWaveformPlot();
    plot_.beginUpdate();
    while (plot_.transferNext(display_, kWavePlotX, kWavePlotY)) {
    }
}

void SynthGui::renderWaveformPlot() {
    plot_.fillScreen(kColorPlot);
    plot_.drawRect(0, 0, kWavePlotWidth, kWavePlotHeight, kColorBorder);
    for (uint8_t division = 1U; division < 4U; ++division) {
        const int16_t gx = (static_cast<int32_t>(kWavePlotWidth - 1) * division) / 4;
        const int16_t gy = (static_cast<int32_t>(kWavePlotHeight - 1) * division) / 4;
        plot_.drawFastVLine(gx, 1, kWavePlotHeight - 2, kColorGrid);
        plot_.drawFastHLine(1, gy, kWavePlotWidth - 2,
                           division == 2U ? kColorCyan : kColorGrid);
    }
    drawWaveformTrace();
}

/*
 * Highlights the endpoint selected for editing.
 */
void SynthGui::drawFrameTabs() {
    drawButton(kFrameAX, kFrameTabY, kFrameTabWidth, kFrameTabHeight,
               "A", activeFrame_ == 0U, kColorCyan);
    drawButton(kFrameBX, kFrameTabY, kFrameTabWidth, kFrameTabHeight,
               "B", activeFrame_ == 1U, kColorOrange);
    if (frameReady_[0]) {
        display_.fillCircle(kFrameAX + 35, kFrameTabY + 4, 2, kColorGreen);
    }
    if (frameReady_[1]) {
        display_.fillCircle(kFrameBX + 35, kFrameTabY + 4, 2, kColorGreen);
    }
}

/*
 * Selects the current endpoint or preview array. STEP endpoints
 * are rendered with horizontal and vertical segments.
 */
void SynthGui::drawWaveformTrace() {
    const int16_t *waveform = showMorphPreview_
        ? previewWaveform_ : editWaveforms_[activeFrame_];
    const bool orthogonal = showMorphPreview_
        ? (frameOrthogonal_[0] && frameOrthogonal_[1])
        : frameOrthogonal_[activeFrame_];
    int16_t previousX = waveformXFromIndex(0U) - kWavePlotX;
    int16_t previousY = waveformYFromAmplitude(waveform[0]) - kWavePlotY;
    for (uint16_t i = 1U; i < kDrawSampleCount; ++i) {
        const int16_t currentX = waveformXFromIndex(i) - kWavePlotX;
        const int16_t currentY = waveformYFromAmplitude(waveform[i]) - kWavePlotY;
        if (orthogonal) {
            plot_.drawLine(previousX, previousY,
                              currentX, previousY, kColorWave);
            if (currentY != previousY) {
                plot_.drawLine(currentX, previousY,
                                  currentX, currentY, kColorWave);
            }
        } else {
            plot_.drawLine(previousX, previousY,
                              currentX, currentY, kColorWave);
        }
        previousX = currentX;
        previousY = currentY;
        if ((i & 31U) == 0U && callbacks_.serviceInput) {
            callbacks_.serviceInput();
        }
    }
}

/*
 * Draws the panel framing and each of the four sliders.
 */
void SynthGui::drawEnvelopePanel() {
    display_.fillRoundRect(kAdsrPanelX, kAdsrPanelY, kAdsrPanelWidth,
                           kAdsrPanelHeight, 5, kColorPanel);
    display_.drawRoundRect(kAdsrPanelX, kAdsrPanelY, kAdsrPanelWidth,
                           kAdsrPanelHeight, 5, kColorBorder);
    for (uint8_t i = 0U; i < 4U; ++i) {
        drawEnvelopeSlider(i);
    }
}

/*
 * Uses the stored slider percentage for the thumb and formats the
 * associated time or sustain value for its label.
 */
void SynthGui::drawEnvelopeSlider(uint8_t index) {
    static const char *const labels[4] = {"A", "D", "S", "R"};
    static const uint16_t accents[4] = {
        kColorCyan, kColorWave, kColorOrange, kColorRed
    };

    if (index >= 4U) {
        return;
    }

    const int16_t centerX = static_cast<int16_t>(sliderCenterX(index));
    const int16_t cellX = centerX - 17;
    display_.fillRect(cellX, kAdsrPanelY + 4, 34,
                      kAdsrPanelHeight - 8, kColorPanel);
    drawCenteredText(cellX, kAdsrPanelY + 7, 34, 12, labels[index],
                     accents[index], kColorPanel, 1U);

    display_.fillRoundRect(centerX - 3, kSliderTop, 6,
                           kSliderBottom - kSliderTop + 1, 2, kColorGrid);

    const int16_t knobY = kSliderBottom - static_cast<int16_t>(
        (envelopePositions_[index] * (kSliderBottom - kSliderTop) + 50U) / 100U);
    display_.fillRect(centerX - 2, knobY, 4,
                      kSliderBottom - knobY + 1, accents[index]);
    display_.fillRoundRect(centerX - 10, knobY - 4, 20, 9, 3,
                           accents[index]);

    char value[10];
    formatEnvelopeValue(envelope_, index, value);
    drawCenteredText(cellX, 197, 34, 10, value, kColorText,
                     kColorPanel, 1U);
}

/*
 * Draws preset slots and the playback/editing buttons.
 */
void SynthGui::drawBottomControls() {
    for (uint8_t slot = 0U; slot < 5U; ++slot) {
        drawPresetButton(slot);
    }
    drawButton(250, kControlY, 68, kControlHeight,
               auditionEnabled_ ? "STOP" : "PLAY",
               auditionEnabled_, kColorGreen);
    drawButton(326, kControlY, 68, kControlHeight, "CLEAR", false,
               kColorRed);
    drawButton(402, kControlY, 70, kControlHeight, "SAVE", false,
               kColorCyan);
}

/*
 * Combines selected-slot highlighting with the file-availability indicator.
 */
void SynthGui::drawPresetButton(uint8_t slot) {
    if (slot >= 5U) {
        return;
    }
    const int16_t x = static_cast<int16_t>(8 + (48 * slot));
    char label[4];
    snprintf(label, sizeof(label), "P%u", slot + 1U);
    drawButton(x, kControlY, 42, kControlHeight, label,
               slot == selectedPreset_, kColorCyan);
    if (presetAvailable_[slot]) {
        display_.fillCircle(x + 35, kControlY + 7, 2, kColorGreen);
    }
}

/*
 * Selects the footer content from the current endpoint availability.
 */
void SynthGui::drawStatusArea() {
    if (morphAvailable()) {
        drawMorphSlider();
        return;
    }

    display_.fillRoundRect(8, kStatusY, 464, kStatusHeight, 4, kColorPanel);
    display_.drawRoundRect(8, kStatusY, 464, kStatusHeight, 4, kColorBorder);
    char line[64];
    snprintf(line, sizeof(line), "P%u | %.50s",
             selectedPreset_ + 1U, status_);
    drawText(15, kStatusY + 11, line, kColorMuted, kColorPanel, 1U);
}

/*
 * Rebuilds the track and resets its previous thumb/percentage positions.
 */
void SynthGui::drawMorphSlider() {
    display_.fillRoundRect(8, kStatusY, 464, kStatusHeight, 4, kColorPanel);
    display_.drawRoundRect(8, kStatusY, 464, kStatusHeight, 4, kColorCyan);
    display_.fillRect(kMorphTrackX, kMorphTrackY - 2,
                      kMorphTrackWidth, 5, kColorGrid);
    display_.drawFastHLine(kMorphTrackX, kMorphTrackY,
                           kMorphTrackWidth, kColorCyan);

    drawText(15, 295, "A", kColorCyan, kColorPanel, 1U);
    drawText(457, 295, "B", kColorOrange, kColorPanel, 1U);
    drawText(209, 282, "MORPH", kColorText, kColorPanel, 1U);
    lastMorphKnobX_ = -1;
    lastMorphPercent_ = -1;
    drawMorphIndicator();
}

/*
 * Erases the previous indicator area and draws the new thumb and percentage.
 */
void SynthGui::drawMorphIndicator() {
    const int16_t knobX = static_cast<int16_t>(
        kMorphTrackX +
        (static_cast<uint32_t>(morphPosition_) * (kMorphTrackWidth - 1)) /
        kMorphPositionMax);
    if (knobX != lastMorphKnobX_) {
        if (lastMorphKnobX_ >= 0) {

            display_.fillRect(lastMorphKnobX_ - 7, kMorphTrackY - 7,
                              15, 15, kColorPanel);
            const int16_t trackEnd = kMorphTrackX + kMorphTrackWidth - 1;
            const int16_t first = clampCoordinate(lastMorphKnobX_ - 7,
                                                  kMorphTrackX, trackEnd);
            const int16_t last = clampCoordinate(lastMorphKnobX_ + 7,
                                                 kMorphTrackX, trackEnd);
            display_.fillRect(first, kMorphTrackY - 2, last - first + 1,
                              5, kColorGrid);
            display_.drawFastHLine(first, kMorphTrackY, last - first + 1,
                                   kColorCyan);
        }
        display_.fillCircle(knobX, kMorphTrackY, 6, kColorOrange);
        display_.drawCircle(knobX, kMorphTrackY, 7, kColorText);
        lastMorphKnobX_ = knobX;
    }

    const uint8_t percent = static_cast<uint8_t>(
        (static_cast<uint32_t>(morphPosition_) * 100U + 32767U) /
        kMorphPositionMax);
    if (percent != lastMorphPercent_) {
        char label[6];
        snprintf(label, sizeof(label), "%3u%%",
                 static_cast<unsigned int>(percent));
        display_.fillRect(245, 282, 24, 8, kColorPanel);

        drawText(245, 282, label, kColorText, kColorText, 1U);
        lastMorphPercent_ = percent;
    }
}

/*
 * Sets text position, size and colors before printing the string.
 */
void SynthGui::drawText(
    int16_t x,
    int16_t y,
    const char *text,
    uint16_t foreground,
    uint16_t background,
    uint8_t size) {
    display_.setTextWrap(false);
    display_.setTextSize(size);
    display_.setTextColor(foreground, background);
    display_.setCursor(x, y);
    display_.print(text);
}

/*
 * Calculates the text origin from the rectangle and fixed-font dimensions.
 */
void SynthGui::drawCenteredText(
    int16_t x,
    int16_t y,
    int16_t width,
    int16_t height,
    const char *text,
    uint16_t foreground,
    uint16_t background,
    uint8_t size) {
    const int16_t textWidth =
        static_cast<int16_t>(strlen(text) * 6U * size);
    const int16_t textHeight = static_cast<int16_t>(8U * size);
    const int16_t textX = x + ((width - textWidth) / 2);
    const int16_t textY = y + ((height - textHeight) / 2);
    drawText(textX, textY, text, foreground, background, size);
}

/*
 * Draws the rounded rectangle and centers its label.
 */
void SynthGui::drawButton(
    int16_t x,
    int16_t y,
    int16_t width,
    int16_t height,
    const char *text,
    bool selected,
    uint16_t accent) {
    const uint16_t fill = selected ? accent : kColorButton;
    const uint16_t textColor = selected ? kColorPlot : kColorText;
    display_.fillRoundRect(x, y, width, height, 5, fill);
    display_.drawRoundRect(x, y, width, height, 5, accent);
    drawCenteredText(x, y, width, height, text, textColor, fill, 1U);
}

/*
 * Compares the point with the control rectangles defined by the layout.
 */
SynthGui::TouchTarget SynthGui::hitTest(int16_t x, int16_t y) const {
    if (pointInRect(x, y, kToolButtonX, kModeButtonY,
                    kToolButtonWidth, kModeButtonHeight)) {
        return TARGET_DRAW_TOOL;
    }
    if (pointInRect(x, y, kSpanButtonX, kModeButtonY,
                    kSpanButtonWidth, kModeButtonHeight)) {
        return TARGET_SPAN_MODE;
    }
    if (pointInRect(x, y, kVelocityButtonX, kModeButtonY,
                    kVelocityButtonWidth, kModeButtonHeight)) {
        return TARGET_VELOCITY;
    }
    if (pointInRect(x, y, kFrameAX, kFrameTabY,
                    kFrameTabWidth, kFrameTabHeight)) {
        return TARGET_FRAME_A;
    }
    if (pointInRect(x, y, kFrameBX, kFrameTabY,
                    kFrameTabWidth, kFrameTabHeight)) {
        return TARGET_FRAME_B;
    }
    if (pointInRect(x, y, kWavePlotX, kWavePlotY,
                    kWavePlotWidth, kWavePlotHeight)) {
        return TARGET_WAVEFORM;
    }

    if (pointInRect(x, y, kAdsrPanelX, kAdsrPanelY,
                    kAdsrPanelWidth, kAdsrPanelHeight)) {
        const int16_t relativeX = x - kAdsrPanelX;
        uint8_t slider = static_cast<uint8_t>(relativeX / 38);
        if (slider > 3U) {
            slider = 3U;
        }
        return static_cast<TouchTarget>(TARGET_ATTACK + slider);
    }

    for (uint8_t slot = 0U; slot < 5U; ++slot) {
        if (pointInRect(x, y, static_cast<int16_t>(8 + (48 * slot)),
                        kControlY, 42, kControlHeight)) {
            return static_cast<TouchTarget>(TARGET_PRESET_1 + slot);
        }
    }

    if (pointInRect(x, y, 250, kControlY, 68, kControlHeight)) {
        return TARGET_AUDITION;
    }
    if (pointInRect(x, y, 326, kControlY, 68, kControlHeight)) {
        return TARGET_CLEAR;
    }
    if (pointInRect(x, y, 402, kControlY, 70, kControlHeight)) {
        return TARGET_SAVE;
    }
    if (morphAvailable() &&
        pointInRect(x, y, 8, kStatusY, 464, kStatusHeight)) {
        return TARGET_MORPH;
    }
    return TARGET_NONE;
}

/*
 * Copies the final imported frame into frame 1 before setting the
 * frame count to two.
 */
void SynthGui::collapseToEditableEndpoints() {
    if (wavetable_.frameCount <= 2U) {
        return;
    }

    const uint16_t last = static_cast<uint16_t>(wavetable_.frameCount - 1U);
    memcpy(wavetable_.frames[1], wavetable_.frames[last],
           sizeof(wavetable_.frames[1]));
    wavetable_.frameCount = 2U;
    frameReady_[0] = true;
    frameReady_[1] = true;
}

/*
 * Resets the point list and begins a replacement trace on the selected endpoint.
 */
void SynthGui::beginWaveformStroke(int16_t x, int16_t y) {
    strokePreviousMorphPreview_ = showMorphPreview_;
    showMorphPreview_ = false;
    morphPreviewPending_ = false;
    strokePointCount_ = 0U;
    strokeHasPoint_ = false;
    strokeFollower_.reset();

    display_.fillRect(kWavePanelX + 5, kWavePanelY + 4, 112, 14,
                      kColorPanel);
    drawText(kWavePanelX + 7, kWavePanelY + 7, "DRAW FRAME",
             kColorText, kColorPanel, 1U);
    drawWaveformGrid();
    updateWaveformStroke(x, y);
    char message[40];
    snprintf(message, sizeof(message), "DRAWING %c: %s + %s",
             activeFrame_ == 0U ? 'A' : 'B',
             drawingTool_ == DRAW_TOOL_FREE ? "FREE" : "STEP",
             spanMode_ == SPAN_MODE_FIT ? "FIT" : "ABS");
    setStatus(message);
}

/*
 * Filters in fractional screen coordinates, then rounds once before recording
 * and drawing the point. The live trace and stored path use the same position.
 */
void SynthGui::updateWaveformStroke(int16_t x, int16_t y) {
    x = clampCoordinate(x, kWavePlotX + 1,
                        kWavePlotX + kWavePlotWidth - 2);
    y = clampCoordinate(y, kWavePlotY + 1,
                        kWavePlotY + kWavePlotHeight - 2);

    if (SYNTH_FREE_RADIAL_ENABLED && drawingTool_ == DRAW_TOOL_FREE) {
        const RadialFollowPoint followed = strokeFollower_.filter(
            static_cast<float>(x), static_cast<float>(y), synthMicros());
        x = clampCoordinate(static_cast<int16_t>(followed.x + 0.5f),
                            kWavePlotX + 1, kWavePlotX + kWavePlotWidth - 2);
        y = clampCoordinate(static_cast<int16_t>(followed.y + 0.5f),
                            kWavePlotY + 1, kWavePlotY + kWavePlotHeight - 2);
    }
    recordWaveformPoint(x, y);
}

/*
 * Stores a phase/amplitude pair and extends the live trace. Repeated FREE points
 * are skipped after the follower rounds to the same display pixel.
 */
void SynthGui::recordWaveformPoint(int16_t x, int16_t y) {
    if (SYNTH_FREE_RADIAL_ENABLED && drawingTool_ == DRAW_TOOL_FREE &&
        strokeHasPoint_ && x == strokeLastX_ && y == strokeLastY_) {
        return;
    }
    const uint16_t index = waveformIndexFromX(x);
    const int16_t amplitude = amplitudeFromY(y);
    appendStrokePoint(index, amplitude);

    if (!strokeHasPoint_) {
        display_.fillCircle(x, y, 2, kColorWave);
        strokeHasPoint_ = true;
    } else {

        display_.drawLine(strokeLastX_, strokeLastY_, x, y, kColorWave);
    }

    strokeLastX_ = x;
    strokeLastY_ = y;
}

/*
 * Validates the completed stroke before replacing any stored frames. Accepted
 * strokes are conditioned and aligned, then the displayed trace is rebuilt
 * from the same samples uploaded to the FPGA.
 */
void SynthGui::finishWaveformStroke() {
    if (!strokeHasPoint_ || (strokePointCount_ == 0U)) {
        return;
    }
    if (SYNTH_FREE_RADIAL_ENABLED && drawingTool_ == DRAW_TOOL_FREE) {
        const RadialFollowPoint endpoint = strokeFollower_.finish();
        recordWaveformPoint(static_cast<int16_t>(endpoint.x + 0.5f),
                            static_cast<int16_t>(endpoint.y + 0.5f));
    }
    strokeHasPoint_ = false;

    int16_t editor[kDrawSampleCount];
    if (!buildEditorWaveform(strokePoints_, strokePointCount_, drawingTool_,
                             spanMode_, editor)) {
        showMorphPreview_ = strokePreviousMorphPreview_;
        if (showMorphPreview_) {
            blendEditorWaveforms(editWaveforms_[0], editWaveforms_[1],
                                 morphPosition_, previewWaveform_);
        }
        const bool freeFit = (drawingTool_ == DRAW_TOOL_FREE) &&
                             (spanMode_ == SPAN_MODE_FIT);
        drawWaveformPanel(freeFit ? "NEED 3 CROSSINGS" : "STROKE FAILED");
        setStatus(freeFit ? "DRAW AT LEAST 3 ZERO CROSSINGS" :
                            "STROKE PROCESSING FAILED");
        return;
    }

    collapseToEditableEndpoints();
    frameReady_[activeFrame_] = true;
    frameOrthogonal_[activeFrame_] = (drawingTool_ == DRAW_TOOL_STEP);
    conditionWaveform(editor, wavetable_.frames[activeFrame_],
                      drawingTool_ == DRAW_TOOL_STEP);
    wavetable_.frameCount = (frameReady_[0] && frameReady_[1]) ? 2U : 1U;

    if (frameReady_[0] && frameReady_[1]) {
        alignFramePhase(wavetable_.frames[0], wavetable_.frames[1]);
    }
    downsampleTableForEditor(wavetable_.frames[0], editWaveforms_[0]);
    if (frameReady_[1]) {
        downsampleTableForEditor(wavetable_.frames[1], editWaveforms_[1]);
    }

    morphPosition_ = (activeFrame_ == 0U) ? 0U : kMorphPositionMax;
    showMorphPreview_ = false;
    morphPreviewPending_ = false;

    drawWaveformPanel();
    drawStatusArea();
    notifyWaveformChanged();

    bool delivered = uploadFrame(activeFrame_);

    if (delivered && (activeFrame_ == 0U) && frameReady_[1]) {
        delivered = uploadFrame(1U);
    }
    if (delivered) {
        delivered = setPlMorph();
    }
    char message[38];
    snprintf(message, sizeof(message), delivered ?
             "FRAME %c AUTO-APPLIED" : "FRAME %c PL UPDATE FAILED",
             activeFrame_ == 0U ? 'A' : 'B');
    setStatus(message);
}

/*
 * Changes the editor selection and redraws the corresponding panel.
 */
void SynthGui::selectDrawFrame(uint8_t frame) {
    if (frame >= 2U) {
        return;
    }
    activeFrame_ = frame;
    showMorphPreview_ = false;
    morphPreviewPending_ = false;
    drawWaveformPanel();
    char message[36];
    snprintf(message, sizeof(message), "FRAME %c SELECTED - DRAW TO REPLACE",
             activeFrame_ == 0U ? 'A' : 'B');
    setStatus(message);
}

/*
 * Updates the tool enum, header and status message.
 */
void SynthGui::toggleDrawingTool() {
    drawingTool_ = (drawingTool_ == DRAW_TOOL_FREE)
        ? DRAW_TOOL_STEP : DRAW_TOOL_FREE;
    drawHeader();
    setStatus(drawingTool_ == DRAW_TOOL_FREE
        ? "DRAW TOOL: FREE (POST-SMOOTHED)"
        : "DRAW TOOL: STEP (AXIS-LOCK ON RELEASE)");
}

/*
 * Updates the span enum, header and status message.
 */
void SynthGui::toggleSpanMode() {
    spanMode_ = (spanMode_ == SPAN_MODE_FIT)
        ? SPAN_MODE_ABS : SPAN_MODE_FIT;
    drawHeader();
    setStatus(spanMode_ == SPAN_MODE_FIT
        ? "SPAN: FIT STRETCHES STROKE TO ONE CYCLE"
        : "SPAN: ABS KEEPS POSITION; BLANK IS ZERO");
}

/*
 * Calculates thumb movement and parameter changes separately.
 * A changed value or unsynchronized envelope triggers the hardware callback.
 */
void SynthGui::updateEnvelopeFromTouch(TouchTarget target, int16_t y) {
    y = clampCoordinate(y, kSliderTop, kSliderBottom);
    const uint32_t distance = static_cast<uint32_t>(kSliderBottom - y);
    const uint32_t span = kSliderBottom - kSliderTop;
    const uint8_t index = static_cast<uint8_t>(target - TARGET_ATTACK);
    if (index >= 4U) {
        return;
    }

    const uint8_t percent = static_cast<uint8_t>(
        (distance * 100U + (index == 2U ? 0U : span / 2U)) / span);
    const bool thumbMoved = envelopePositions_[index] != percent;
    envelopePositions_[index] = percent;
    const EnvelopeSettings previous = envelope_;

    if (index == 0U) {
        envelope_.attackMs = adsrTimeFromPercent(percent);
    } else if (index == 1U) {
        envelope_.decayMs = adsrTimeFromPercent(percent);
    } else if (index == 2U) {
        envelope_.sustainPercent = percent;
    } else {
        envelope_.releaseMs = adsrTimeFromPercent(percent);
    }

    const bool changed = previous.attackMs != envelope_.attackMs ||
                         previous.decayMs != envelope_.decayMs ||
                         previous.sustainPercent != envelope_.sustainPercent ||
                         previous.releaseMs != envelope_.releaseMs;
    if (changed || !envelopeSynced_) {
        envelopeSynced_ = notifyEnvelopeChanged();
    }
    if (changed || thumbMoved) {
        drawEnvelopeSlider(index);
    }
}

/*
 * Caches the quantized touchscreen step and sends a new target when it changes.
 */
void SynthGui::updateMorphFromTouch(int16_t x) {
    const uint16_t requested = morphPositionFromX(x);
    const uint16_t step = static_cast<uint16_t>(
        (static_cast<uint32_t>(requested) * SYNTH_MORPH_CONTROL_STEPS +
         (kMorphPositionMax / 2U)) / kMorphPositionMax);

    if (step == lastTouchMorphStep_) {
        return;
    }
    lastTouchMorphStep_ = step;
    applyMorphPosition(static_cast<uint16_t>(
        (static_cast<uint32_t>(step) * kMorphPositionMax) / SYNTH_MORPH_CONTROL_STEPS));
}

/*
 * Clears the touchscreen step cache and applies the MIDI target.
 */
void SynthGui::setMidiMorphPosition(uint16_t position) {
    if (begun_) {
        applyMorphPosition(position);
    }
}

/*
 * Sends the target coefficient and requests the next indicator and plot updates.
 */
void SynthGui::applyMorphPosition(uint16_t position) {
    if (!morphAvailable() || position == morphPosition_) {
        return;
    }
    morphPosition_ = position;

    if (!setPlMorph()) {
        setStatus("MORPH TARGET UPDATE FAILED");
    }
    morphIndicatorPending_ = true;
    morphPreviewPending_ = true;
}

/*
 * Finishes one changed pixel span per pass. A completed preview is followed
 * by the latest requested target when its refresh interval has elapsed.
 */
void SynthGui::serviceMorphPreview() {
    const uint32_t now = synthMicros();
    if (morphIndicatorPending_ &&
        static_cast<uint32_t>(now - lastMorphIndicatorUs_) >=
            SYNTH_MORPH_INDICATOR_INTERVAL_US) {
        morphIndicatorPending_ = false;
        lastMorphIndicatorUs_ = now;
        drawMorphIndicator();
    }
    if (plot_.pending()) {
        plot_.transferNext(display_, kWavePlotX, kWavePlotY);
        return;
    }
    if (morphPreviewPending_ && activeTarget_ != TARGET_WAVEFORM &&
        static_cast<uint32_t>(now - lastMorphPreviewUs_) >=
            SYNTH_MORPH_PREVIEW_INTERVAL_US) {
        morphPreviewPending_ = false;
        lastMorphPreviewUs_ = now;
        refreshMorphPreview();
    }
}

/*
 * Dispatches the selected target to its preset, drawing or playback action.
 */
void SynthGui::handleButton(TouchTarget target) {
    if ((target >= TARGET_PRESET_1) && (target <= TARGET_PRESET_5)) {
        recallPreset(static_cast<uint8_t>(target - TARGET_PRESET_1));
    } else if (target == TARGET_AUDITION) {
        toggleAudition();
    } else if (target == TARGET_CLEAR) {
        clearWaveform();
    } else if (target == TARGET_SAVE) {
        saveSelectedPreset();
    } else if (target == TARGET_DRAW_TOOL) {
        toggleDrawingTool();
    } else if (target == TARGET_SPAN_MODE) {
        toggleSpanMode();
    } else if (target == TARGET_VELOCITY) {
        toggleVelocity();
    }
}

/*
 * Zeros the selected editor and full-resolution arrays before
 * redrawing and uploading the endpoint.
 */
void SynthGui::clearWaveform() {
    collapseToEditableEndpoints();
    memset(editWaveforms_[activeFrame_], 0,
           sizeof(editWaveforms_[activeFrame_]));
    memset(wavetable_.frames[activeFrame_], 0,
           sizeof(wavetable_.frames[activeFrame_]));
    frameReady_[activeFrame_] = true;
    frameOrthogonal_[activeFrame_] = false;
    wavetable_.frameCount = (frameReady_[0] && frameReady_[1]) ? 2U : 1U;
    morphPosition_ = (activeFrame_ == 0U) ? 0U : kMorphPositionMax;
    showMorphPreview_ = false;
    morphPreviewPending_ = false;

    drawWaveformPanel();
    drawStatusArea();
    notifyWaveformChanged();
    bool delivered = uploadFrame(activeFrame_);
    if (delivered) {
        delivered = setPlMorph();
    }
    setStatus(delivered ? "FRAME CLEARED AND AUTO-APPLIED" :
                          "CLEAR PL UPDATE FAILED");
}

/*
 * Updates the slot indicator after the backend confirms a complete save.
 */
void SynthGui::saveSelectedPreset() {
    if ((callbacks_.presetSave == 0) || (wavetable_.frameCount == 0U)) {
        setStatus("SD SAVE NOT AVAILABLE");
        return;
    }

    if (callbacks_.presetSave(selectedPreset_, &wavetable_,
                              callbacks_.context)) {
        presetAvailable_[selectedPreset_] = true;
        drawPresetButton(selectedPreset_);
        char message[36];
        snprintf(message, sizeof(message), "PRESET P%u SAVED TO SD",
                 selectedPreset_ + 1U);
        setStatus(message);
    } else {
        setStatus("SD SAVE FAILED - SEE UART");
    }
}

/*
 * Stores the requested PLAY state after the hardware callback accepts it.
 */
void SynthGui::toggleAudition() {
    const bool requested = !auditionEnabled_;
    bool accepted = false;
    if (callbacks_.auditionChanged != 0) {
        accepted = callbacks_.auditionChanged(requested, callbacks_.context);
    }

    if (accepted) {
        auditionEnabled_ = requested;
        drawBottomControls();
        setStatus(auditionEnabled_ ?
                  "AUDITION ON - START VOLUME LOW" : "AUDITION OFF");
    } else {
        setStatus("AUDIO CONTROL NOT READY");
    }
}

/*
 * Uses setVelocityState after the hardware callback accepts the new mode.
 */
void SynthGui::toggleVelocity() {
    const bool requested = !velocityEnabled_;
    if (callbacks_.velocityChanged != 0 &&
        callbacks_.velocityChanged(requested, callbacks_.context)) {
        setVelocityState(requested);
        setStatus(requested ? "MIDI VELOCITY ON" : "MIDI VELOCITY OFF");
    } else {
        setStatus("MIDI VELOCITY UNAVAILABLE - CHECK BITSTREAM");
    }
}

/*
 * Loads into a static temporary table, then replaces the active table
 * after a successful read. The temporary table is stored in DDR.
 */
void SynthGui::recallPreset(uint8_t slot) {
    if (slot >= 5U) {
        return;
    }

    const uint8_t oldSlot = selectedPreset_;
    selectedPreset_ = slot;
    drawPresetButton(oldSlot);
    drawPresetButton(selectedPreset_);

    if (callbacks_.presetExists != 0) {
        presetAvailable_[slot] =
            callbacks_.presetExists(slot, callbacks_.context);
    }
    if (!presetAvailable_[slot]) {
        char message[28];
        snprintf(message, sizeof(message), "P%u EMPTY - PRESS SAVE",
                 slot + 1U);
        setStatus(message);
        return;
    }
    if (callbacks_.presetLoad == 0) {
        setStatus("SD LOAD NOT AVAILABLE");
        return;
    }

    static WavetableData loaded;
    loaded.frameCount = 0U;
    if (!callbacks_.presetLoad(slot, &loaded, callbacks_.context) ||
        (loaded.frameCount == 0U) ||
        (loaded.frameCount > kMaxWavetableFrames)) {
        setStatus("SD LOAD FAILED - SEE UART");
        return;
    }
    memcpy(&wavetable_, &loaded, sizeof(wavetable_));
    alignWavetablePhases(&wavetable_);

    downsampleTableForEditor(wavetable_.frames[0], editWaveforms_[0]);
    if (wavetable_.frameCount > 1U) {
        downsampleTableForEditor(
            wavetable_.frames[wavetable_.frameCount - 1U],
            editWaveforms_[1]);
    } else {
        memset(editWaveforms_[1], 0, sizeof(editWaveforms_[1]));
    }
    frameReady_[0] = true;
    frameReady_[1] = wavetable_.frameCount > 1U;
    frameOrthogonal_[0] = false;
    frameOrthogonal_[1] = false;
    activeFrame_ = 0U;
    morphPosition_ = 0U;
    showMorphPreview_ = false;
    morphPreviewPending_ = false;

    drawWaveformPanel();
    drawStatusArea();
    notifyWaveformChanged();

    const bool delivered = uploadAllEndpoints(false);
    char message[40];
    snprintf(message, sizeof(message), delivered ?
             "P%u LOADED" : "P%u LOADED, PL UPDATE FAILED",
             slot + 1U);
    setStatus(message);
}

/*
 * Queries the existence callback for each of the five slots.
 */
void SynthGui::refreshPresetAvailability() {
    for (uint8_t slot = 0U; slot < 5U; ++slot) {
        presetAvailable_[slot] = (callbacks_.presetExists != 0) &&
            callbacks_.presetExists(slot, callbacks_.context);
    }
}

/*
 * Passes the current editor array to the waveform callback.
 */
void SynthGui::notifyWaveformChanged() {
    if (callbacks_.waveformChanged != 0) {
        callbacks_.waveformChanged(editWaveforms_[activeFrame_],
                                   kDrawSampleCount, callbacks_.context);
    }
}

/*
 * Calls the envelope callback with the current settings and returns its result.
 */
bool SynthGui::notifyEnvelopeChanged() {
    return callbacks_.envelopeChanged != 0 &&
           callbacks_.envelopeChanged(&envelope_, callbacks_.context);
}

/*
 * Selects frame 0 for A and frameCount-1 for B before calling the upload adapter.
 */
bool SynthGui::uploadFrame(uint8_t frame) {
    if ((frame > 1U) || (wavetable_.frameCount == 0U) ||
        (callbacks_.uploadFrameToPl == 0)) {
        return false;
    }

    uint16_t sourceFrame = 0U;
    if ((frame == 1U) && (wavetable_.frameCount > 1U)) {

        sourceFrame = static_cast<uint16_t>(wavetable_.frameCount - 1U);
    }
    return callbacks_.uploadFrameToPl(
        frame, wavetable_.frames[sourceFrame], kPlTableSampleCount,
        &envelope_, callbacks_.context);
}

/*
 * Sends each stage after the preceding stage succeeds.
 */
bool SynthGui::uploadAllEndpoints(bool reportStatus) {
    bool delivered = uploadFrame(0U);
    if (delivered) {

        delivered = uploadFrame(1U);
    }
    if (delivered) {
        delivered = setPlMorph();
    }

    if (reportStatus) {
        setStatus(delivered ? "PL ENDPOINTS UPDATED" :
                              "PL ENDPOINT UPDATE FAILED");
    }
    return delivered;
}

/*
 * Calls the registered adapter with morphPosition_ and the callback context.
 */
bool SynthGui::setPlMorph() {
    return callbacks_.setMorphOnPl != 0 &&
           callbacks_.setMorphOnPl(morphPosition_, callbacks_.context);
}

/*
 * Thins alternate older points when the fixed stroke buffer fills,
 * then appends the current phase/amplitude pair.
 */
void SynthGui::appendStrokePoint(uint16_t index, int16_t amplitude) {
    if (index >= kDrawSampleCount) {
        index = kDrawSampleCount - 1U;
    }

    if (strokePointCount_ >= kMaxStrokePoints) {

        uint16_t destination = 1U;
        for (uint16_t source = 2U; source < strokePointCount_;
             source = static_cast<uint16_t>(source + 2U)) {
            strokePoints_[destination++] = strokePoints_[source];
        }
        strokePointCount_ = destination;
    }

    strokePoints_[strokePointCount_].index = index;
    strokePoints_[strokePointCount_].amplitude = amplitude;
    ++strokePointCount_;
}

/*
 * Captures the current endpoint blend for an incremental plot update.
 */
void SynthGui::refreshMorphPreview() {
    if (!morphAvailable()) {
        return;
    }

    if (!showMorphPreview_) {
        display_.fillRect(kWavePanelX + 5, kWavePanelY + 4, 112, 14,
                          kColorPanel);
        drawText(kWavePanelX + 7, kWavePanelY + 7, "MORPH PREVIEW",
                 kColorText, kColorPanel, 1U);
    }
    showMorphPreview_ = true;
    blendEditorWaveforms(editWaveforms_[0], editWaveforms_[1],
                         morphPosition_, previewWaveform_);

    renderWaveformPlot();
    plot_.beginUpdate();
}

/*
 * Tests the frame count and both endpoint-ready flags.
 */
bool SynthGui::morphAvailable() const {
    return (wavetable_.frameCount > 1U) && frameReady_[0] && frameReady_[1];
}

/*
 * Clamps the position to the plot before converting it to a phase index.
 */
uint16_t SynthGui::waveformIndexFromX(int16_t x) const {
    x = clampCoordinate(x, kWavePlotX + 1,
                        kWavePlotX + kWavePlotWidth - 2);
    const int32_t numerator = static_cast<int32_t>(x - (kWavePlotX + 1)) *
        (kDrawSampleCount - 1U);
    return static_cast<uint16_t>(
        numerator / static_cast<int32_t>(kWavePlotWidth - 3));
}

/*
 * Reverses screen y direction when calculating signed amplitude.
 */
int16_t SynthGui::amplitudeFromY(int16_t y) const {
    y = clampCoordinate(y, kWavePlotY + 1,
                        kWavePlotY + kWavePlotHeight - 2);
    const int32_t range = kWavePlotHeight - 3;
    const int32_t position = y - (kWavePlotY + 1);
    const int32_t amplitude = 32767 - ((position * 65535) / range);
    return static_cast<int16_t>(amplitude);
}

/*
 * Maps the phase index across the plot width.
 */
int16_t SynthGui::waveformXFromIndex(uint16_t index) const {
    return static_cast<int16_t>(
        kWavePlotX + 1 +
        (static_cast<int32_t>(index) * (kWavePlotWidth - 3)) /
        (kDrawSampleCount - 1U));
}

/*
 * Uses widened arithmetic to map amplitude into the plot height.
 */
int16_t SynthGui::waveformYFromAmplitude(int16_t amplitude) const {
    const int32_t normalized = 32767 - static_cast<int32_t>(amplitude);
    return static_cast<int16_t>(
        kWavePlotY + 1 +
        (normalized * (kWavePlotHeight - 3)) / 65535);
}

/*
 * Maps the bounded slider position across the full coefficient range.
 */
uint16_t SynthGui::morphPositionFromX(int16_t x) const {
    x = clampCoordinate(x, kMorphTrackX,
                        kMorphTrackX + kMorphTrackWidth - 1);
    return static_cast<uint16_t>(
        (static_cast<uint32_t>(x - kMorphTrackX) * kMorphPositionMax) /
        (kMorphTrackWidth - 1));
}

}

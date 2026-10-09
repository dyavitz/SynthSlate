#include "synth_gui.h"

#include <stdio.h>
#include <string.h>

#include "synth_board_config.h"

namespace synthslate {
namespace {

static const int16_t kScreenWidth = 480;
static const int16_t kScreenHeight = 320;
static const int16_t kHeaderHeight = 32;
static const int16_t kToolButtonX = 156;
static const int16_t kToolButtonWidth = 64;
static const int16_t kSpanButtonX = 226;
static const int16_t kSpanButtonWidth = 54;
static const int16_t kModeButtonY = 4;
static const int16_t kModeButtonHeight = 24;

static const int16_t kWavePanelX = 8;
static const int16_t kWavePanelY = 42;
static const int16_t kWavePanelWidth = 302;
static const int16_t kWavePanelHeight = 180;
static const int16_t kWavePlotX = 12;
static const int16_t kWavePlotY = 66;
static const int16_t kWavePlotWidth = 294;
static const int16_t kWavePlotHeight = 150;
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

static int16_t clampCoordinate(int16_t value, int16_t low, int16_t high) {
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

static uint16_t sliderCenterX(uint8_t index) {
    return static_cast<uint16_t>(337U + (38U * index));
}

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

} // namespace

SynthGui::SynthGui(ILI9488 &display)
    : display_(display),
      strokePointCount_(0U),
      activeFrame_(0U),
      selectedPreset_(0U),
      morphPosition_(0U),
      drawingTool_(DRAW_TOOL_FREE),
      spanMode_(SPAN_MODE_FIT),
      begun_(false),
      plReady_(false),
      auditionEnabled_(false),
      previousPressed_(false),
      activeTarget_(TARGET_NONE),
      showMorphPreview_(false),
      lastMorphPreviewBucket_(0xFFFFU),
      strokeHasPoint_(false),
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

    makeDefaultWaveform(editWaveforms_[0]);
    conditionWaveform(editWaveforms_[0], wavetable_.frames[0]);
    downsampleTableForEditor(wavetable_.frames[0], editWaveforms_[0]);
    wavetable_.frameCount = 1U;

    strncpy(status_, "DRAW FRAME A, THEN FRAME B", sizeof(status_) - 1U);
    status_[sizeof(status_) - 1U] = '\0';
}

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

void SynthGui::setCallbacks(const GuiCallbacks &callbacks) {
    callbacks_ = callbacks;
}

void SynthGui::setPlReady(bool ready) {
    plReady_ = ready;
    if (begun_) {
        drawHeader();
    }
}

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

void SynthGui::forceApply() {
    uploadAllEndpoints(true);
}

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
            setStatus("ADSR UPDATED - PL SUPPORT LATER");
        } else if (activeTarget_ == TARGET_MORPH) {
            refreshMorphPreview(true);
        }
        activeTarget_ = TARGET_NONE;
    }

    previousPressed_ = pressed;
}

void SynthGui::drawWholeScreen() {
    display_.fillScreen(kColorBackground);
    drawHeader();
    drawWaveformPanel();
    drawEnvelopePanel();
    drawBottomControls();
    drawStatusArea();
}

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

    char frameText[16];
    snprintf(frameText, sizeof(frameText), "%u FRAME%s",
             wavetable_.frameCount,
             (wavetable_.frameCount == 1U) ? "" : "S");
    drawText(290, 12, frameText, kColorMuted, kColorHeader, 1U);
    drawText(408, 12, plReady_ ? "PL READY" : "PL OPEN",
             plReady_ ? kColorGreen : kColorOrange, kColorHeader, 1U);
}

void SynthGui::drawWaveformPanel() {
    display_.fillRoundRect(kWavePanelX, kWavePanelY, kWavePanelWidth,
                           kWavePanelHeight, 5, kColorPanel);
    display_.drawRoundRect(kWavePanelX, kWavePanelY, kWavePanelWidth,
                           kWavePanelHeight, 5, kColorBorder);
    drawText(kWavePanelX + 7, kWavePanelY + 7, "DRAW FRAME",
             kColorText, kColorPanel, 1U);
    drawFrameTabs();

    drawWaveformPlot();
}

void SynthGui::drawWaveformGrid() {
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

void SynthGui::drawWaveformPlot() {
    drawWaveformGrid();
    drawWaveformTrace();
}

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

void SynthGui::drawWaveformTrace() {
    const int16_t *waveform = showMorphPreview_
        ? previewWaveform_ : editWaveforms_[activeFrame_];
    const bool orthogonal = showMorphPreview_
        ? (frameOrthogonal_[0] && frameOrthogonal_[1])
        : frameOrthogonal_[activeFrame_];
    int16_t previousX = waveformXFromIndex(0U);
    int16_t previousY = waveformYFromAmplitude(waveform[0]);
    for (uint16_t i = 1U; i < kDrawSampleCount; ++i) {
        const int16_t currentX = waveformXFromIndex(i);
        const int16_t currentY = waveformYFromAmplitude(waveform[i]);
        if (orthogonal) {
            display_.drawLine(previousX, previousY,
                              currentX, previousY, kColorWave);
            if (currentY != previousY) {
                display_.drawLine(currentX, previousY,
                                  currentX, currentY, kColorWave);
            }
        } else {
            display_.drawLine(previousX, previousY,
                              currentX, currentY, kColorWave);
        }
        previousX = currentX;
        previousY = currentY;
    }
}

void SynthGui::drawEnvelopePanel() {
    display_.fillRoundRect(kAdsrPanelX, kAdsrPanelY, kAdsrPanelWidth,
                           kAdsrPanelHeight, 5, kColorPanel);
    display_.drawRoundRect(kAdsrPanelX, kAdsrPanelY, kAdsrPanelWidth,
                           kAdsrPanelHeight, 5, kColorBorder);
    for (uint8_t i = 0U; i < 4U; ++i) {
        drawEnvelopeSlider(i);
    }
}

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

    uint32_t normalized = 0U;
    if (index == 0U) {
        normalized = (static_cast<uint32_t>(envelope_.attackMs) * 100U) / 4000U;
    } else if (index == 1U) {
        normalized = (static_cast<uint32_t>(envelope_.decayMs) * 100U) / 4000U;
    } else if (index == 2U) {
        normalized = envelope_.sustainPercent;
    } else {
        normalized = (static_cast<uint32_t>(envelope_.releaseMs) * 100U) / 6000U;
    }
    if (normalized > 100U) {
        normalized = 100U;
    }

    const int16_t knobY = kSliderBottom -
        static_cast<int16_t>((normalized * (kSliderBottom - kSliderTop)) / 100U);
    display_.fillRect(centerX - 2, knobY, 4,
                      kSliderBottom - knobY + 1, accents[index]);
    display_.fillRoundRect(centerX - 10, knobY - 4, 20, 9, 3,
                           accents[index]);

    char value[10];
    formatEnvelopeValue(envelope_, index, value);
    drawCenteredText(cellX, 197, 34, 10, value, kColorText,
                     kColorPanel, 1U);
}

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

void SynthGui::drawMorphSlider() {
    display_.fillRoundRect(8, kStatusY, 464, kStatusHeight, 4, kColorPanel);
    display_.drawRoundRect(8, kStatusY, 464, kStatusHeight, 4, kColorCyan);
    display_.fillRoundRect(kMorphTrackX, kMorphTrackY - 2,
                           kMorphTrackWidth, 5, 2, kColorGrid);
    display_.drawFastHLine(kMorphTrackX, kMorphTrackY,
                           kMorphTrackWidth, kColorCyan);

    const int16_t knobX = static_cast<int16_t>(
        kMorphTrackX +
        (static_cast<uint32_t>(morphPosition_) * (kMorphTrackWidth - 1)) /
        kMorphPositionMax);
    display_.fillCircle(knobX, kMorphTrackY, 6, kColorOrange);
    display_.drawCircle(knobX, kMorphTrackY, 7, kColorText);

    drawText(15, 295, "A", kColorCyan, kColorPanel, 1U);
    drawText(457, 295, "B", kColorOrange, kColorPanel, 1U);
    char label[32];
    const uint16_t percent = static_cast<uint16_t>(
        (static_cast<uint32_t>(morphPosition_) * 100U + 32767U) /
        kMorphPositionMax);
    snprintf(label, sizeof(label), "WT POS %u%% | %u FRAMES",
             percent, wavetable_.frameCount);
    drawCenteredText(120, 281, 240, 10, label,
                     kColorText, kColorPanel, 1U);
}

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

SynthGui::TouchTarget SynthGui::hitTest(int16_t x, int16_t y) const {
    if (pointInRect(x, y, kToolButtonX, kModeButtonY,
                    kToolButtonWidth, kModeButtonHeight)) {
        return TARGET_DRAW_TOOL;
    }
    if (pointInRect(x, y, kSpanButtonX, kModeButtonY,
                    kSpanButtonWidth, kModeButtonHeight)) {
        return TARGET_SPAN_MODE;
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

void SynthGui::beginWaveformStroke(int16_t x, int16_t y) {
    collapseToEditableEndpoints();
    showMorphPreview_ = false;
    lastMorphPreviewBucket_ = 0xFFFFU;
    strokePointCount_ = 0U;
    strokeHasPoint_ = false;
    // Clear only the plot once at pen-down. No filtering, resampling, LCD
    // panel rebuild, or table transfer runs while the stylus is moving.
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

void SynthGui::updateWaveformStroke(int16_t x, int16_t y) {
    x = clampCoordinate(x, kWavePlotX + 1,
                        kWavePlotX + kWavePlotWidth - 2);
    y = clampCoordinate(y, kWavePlotY + 1,
                        kWavePlotY + kWavePlotHeight - 2);

    const uint16_t index = waveformIndexFromX(x);
    const int16_t amplitude = amplitudeFromY(y);
    appendStrokePoint(index, amplitude);

    if (!strokeHasPoint_) {
        display_.fillCircle(x, y, 2, kColorWave);
        strokeHasPoint_ = true;
    } else {
        // Both tools show the unmodified low-latency pen trace while pressed.
        // STEP infers and displays its orthogonal corners only after release,
        // when the complete gesture is available.
        display_.drawLine(strokeLastX_, strokeLastY_, x, y, kColorWave);
    }

    strokeLastX_ = x;
    strokeLastY_ = y;
}

void SynthGui::finishWaveformStroke() {
    if (!strokeHasPoint_ || (strokePointCount_ == 0U)) {
        return;
    }
    strokeHasPoint_ = false;

    int16_t editor[kDrawSampleCount];
    if (!buildEditorWaveform(strokePoints_, strokePointCount_, drawingTool_,
                             spanMode_, editor)) {
        setStatus("STROKE PROCESSING FAILED");
        return;
    }

    frameReady_[activeFrame_] = true;
    frameOrthogonal_[activeFrame_] = (drawingTool_ == DRAW_TOOL_STEP);
    conditionWaveform(editor, wavetable_.frames[activeFrame_],
                      drawingTool_ == DRAW_TOOL_STEP);
    wavetable_.frameCount = (frameReady_[0] && frameReady_[1]) ? 2U : 1U;

    // Frame B is circularly shifted only after both frames are safe. The
    // editor traces are then regenerated from the exact processed PL data, so
    // FIT stretching, smoothing, DC removal, seam handling, normalization,
    // and phase alignment are all visible rather than hidden.
    if (frameReady_[0] && frameReady_[1]) {
        alignFramePhase(wavetable_.frames[0], wavetable_.frames[1]);
    }
    downsampleTableForEditor(wavetable_.frames[0], editWaveforms_[0]);
    if (frameReady_[1]) {
        downsampleTableForEditor(wavetable_.frames[1], editWaveforms_[1]);
    }

    morphPosition_ = (activeFrame_ == 0U) ? 0U : kMorphPositionMax;
    showMorphPreview_ = false;
    lastMorphPreviewBucket_ = 0xFFFFU;

    drawWaveformPanel();
    drawStatusArea();
    drawHeader();
    notifyWaveformChanged();

    bool delivered = uploadFrame(activeFrame_);
    // Replacing A changes B's best circular alignment, so B must be refreshed
    // as well when it already exists.
    if (delivered && (activeFrame_ == 0U) && frameReady_[1]) {
        delivered = uploadFrame(1U);
    }
    if (delivered) {
        delivered = setPlMorph(false);
    }
    char message[38];
    snprintf(message, sizeof(message), delivered ?
             "FRAME %c AUTO-APPLIED" : "FRAME %c PL UPDATE FAILED",
             activeFrame_ == 0U ? 'A' : 'B');
    setStatus(message);
}

void SynthGui::selectDrawFrame(uint8_t frame) {
    if (frame >= 2U) {
        return;
    }
    activeFrame_ = frame;
    showMorphPreview_ = false;
    lastMorphPreviewBucket_ = 0xFFFFU;
    drawWaveformPanel();
    char message[36];
    snprintf(message, sizeof(message), "FRAME %c SELECTED - DRAW TO REPLACE",
             activeFrame_ == 0U ? 'A' : 'B');
    setStatus(message);
}

void SynthGui::toggleDrawingTool() {
    drawingTool_ = (drawingTool_ == DRAW_TOOL_FREE)
        ? DRAW_TOOL_STEP : DRAW_TOOL_FREE;
    drawHeader();
    setStatus(drawingTool_ == DRAW_TOOL_FREE
        ? "DRAW TOOL: FREE (POST-SMOOTHED)"
        : "DRAW TOOL: STEP (AXIS-LOCK ON RELEASE)");
}

void SynthGui::toggleSpanMode() {
    spanMode_ = (spanMode_ == SPAN_MODE_FIT)
        ? SPAN_MODE_ABS : SPAN_MODE_FIT;
    drawHeader();
    setStatus(spanMode_ == SPAN_MODE_FIT
        ? "SPAN: FIT STRETCHES STROKE TO ONE CYCLE"
        : "SPAN: ABS KEEPS POSITION; BLANK IS ZERO");
}

void SynthGui::updateEnvelopeFromTouch(TouchTarget target, int16_t y) {
    y = clampCoordinate(y, kSliderTop, kSliderBottom);
    const uint32_t normalized = static_cast<uint32_t>(
        (kSliderBottom - y) * 100) /
        static_cast<uint32_t>(kSliderBottom - kSliderTop);
    const uint8_t index = static_cast<uint8_t>(target - TARGET_ATTACK);

    if (index == 0U) {
        envelope_.attackMs = static_cast<uint16_t>((normalized * 4000U) / 100U);
    } else if (index == 1U) {
        envelope_.decayMs = static_cast<uint16_t>((normalized * 4000U) / 100U);
    } else if (index == 2U) {
        envelope_.sustainPercent = static_cast<uint8_t>(normalized);
    } else if (index == 3U) {
        envelope_.releaseMs = static_cast<uint16_t>((normalized * 6000U) / 100U);
    } else {
        return;
    }

    drawEnvelopeSlider(index);
    notifyEnvelopeChanged();
}

void SynthGui::updateMorphFromTouch(int16_t x) {
    const uint16_t requested = morphPositionFromX(x);
    const uint32_t step =
        (static_cast<uint32_t>(requested) * SYNTH_MORPH_CONTROL_STEPS +
         (kMorphPositionMax / 2U)) /
        kMorphPositionMax;
    uint16_t quantized = static_cast<uint16_t>(
        (step * kMorphPositionMax) / SYNTH_MORPH_CONTROL_STEPS);
    if (step >= SYNTH_MORPH_CONTROL_STEPS) {
        quantized = kMorphPositionMax;
    }
    if (quantized == morphPosition_) {
        return;
    }

    morphPosition_ = quantized;
    // Send the tiny coefficient command first. LCD preview redraws are
    // intentionally throttled and never delay the PL target update.
    if (!setPlMorph(false)) {
        setStatus("MORPH TARGET UPDATE FAILED");
    }
    drawMorphSlider();
    refreshMorphPreview(false);
}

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
    }
}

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
    lastMorphPreviewBucket_ = 0xFFFFU;

    drawWaveformPanel();
    drawStatusArea();
    drawHeader();
    notifyWaveformChanged();
    bool delivered = uploadFrame(activeFrame_);
    if (delivered) {
        delivered = setPlMorph(false);
    }
    setStatus(delivered ? "FRAME CLEARED AND AUTO-APPLIED" :
                          "CLEAR PL UPDATE FAILED");
}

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

    // Preserve the current sound if a card read fails midway.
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
    lastMorphPreviewBucket_ = 0xFFFFU;

    drawWaveformPanel();
    drawStatusArea();
    drawHeader();
    notifyWaveformChanged();

    const bool delivered = uploadAllEndpoints(false);
    char message[40];
    snprintf(message, sizeof(message), delivered ?
             "P%u LOADED: %u FRAMES" : "P%u LOADED, PL UPDATE FAILED",
             slot + 1U, wavetable_.frameCount);
    setStatus(message);
}

void SynthGui::refreshPresetAvailability() {
    for (uint8_t slot = 0U; slot < 5U; ++slot) {
        presetAvailable_[slot] = (callbacks_.presetExists != 0) &&
            callbacks_.presetExists(slot, callbacks_.context);
    }
}

void SynthGui::notifyWaveformChanged() {
    if (callbacks_.waveformChanged != 0) {
        callbacks_.waveformChanged(editWaveforms_[activeFrame_],
                                   kDrawSampleCount, callbacks_.context);
    }
}

void SynthGui::notifyEnvelopeChanged() {
    if (callbacks_.envelopeChanged != 0) {
        callbacks_.envelopeChanged(&envelope_, callbacks_.context);
    }
}

bool SynthGui::uploadFrame(uint8_t frame) {
    if ((frame > 1U) || (wavetable_.frameCount == 0U) ||
        (callbacks_.uploadFrameToPl == 0)) {
        return false;
    }

    uint16_t sourceFrame = 0U;
    if ((frame == 1U) && (wavetable_.frameCount > 1U)) {
        // The real-time PL path stores two endpoints. Imported tables retain
        // all frames on SD/DDR, while this revision auditions first-to-last.
        sourceFrame = static_cast<uint16_t>(wavetable_.frameCount - 1U);
    }
    return callbacks_.uploadFrameToPl(
        frame, wavetable_.frames[sourceFrame], kPlTableSampleCount,
        &envelope_, callbacks_.context);
}

bool SynthGui::uploadAllEndpoints(bool reportStatus) {
    bool delivered = uploadFrame(0U);
    if (delivered) {
        // Before B is drawn, mirror A into both PL endpoints. This guarantees
        // deterministic output even if a stale morph target survived reset.
        delivered = uploadFrame(1U);
    }
    if (delivered) {
        delivered = setPlMorph(false);
    }

    plReady_ = delivered;
    if (begun_) {
        drawHeader();
    }
    if (reportStatus) {
        setStatus(delivered ? "PL ENDPOINTS UPDATED" :
                              "PL ENDPOINT UPDATE FAILED");
    }
    return delivered;
}

bool SynthGui::setPlMorph(bool reportStatus) {
    bool delivered = false;
    if (callbacks_.setMorphOnPl != 0) {
        delivered = callbacks_.setMorphOnPl(
            morphPosition_, callbacks_.context);
    }
    if (plReady_ != delivered) {
        plReady_ = delivered;
        if (begun_) {
            drawHeader();
        }
    }
    if (reportStatus) {
        setStatus(delivered ? "PL MORPH TARGET UPDATED" :
                              "PL MORPH TARGET FAILED");
    }
    return delivered;
}

void SynthGui::appendStrokePoint(uint16_t index, int16_t amplitude) {
    if (index >= kDrawSampleCount) {
        index = kDrawSampleCount - 1U;
    }

    if (strokePointCount_ >= kMaxStrokePoints) {
        // A stroke longer than roughly five seconds at the supplied 5 ms poll
        // rate is compacted in place. Preserve the first point and every other
        // later point, then continue collecting instead of freezing the path.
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

void SynthGui::refreshMorphPreview(bool force) {
    if (!morphAvailable()) {
        return;
    }

    uint16_t bucket = static_cast<uint16_t>(
        (static_cast<uint32_t>(morphPosition_) *
         SYNTH_MORPH_PREVIEW_STEPS + (kMorphPositionMax / 2U)) /
        kMorphPositionMax);
    if (bucket > SYNTH_MORPH_PREVIEW_STEPS) {
        bucket = SYNTH_MORPH_PREVIEW_STEPS;
    }
    if (!force && (bucket == lastMorphPreviewBucket_)) {
        return;
    }

    lastMorphPreviewBucket_ = bucket;
    showMorphPreview_ = true;
    blendEditorWaveforms(editWaveforms_[0], editWaveforms_[1],
                         morphPosition_, previewWaveform_);

    // Only the waveform plot and its small title are refreshed. The rest of
    // the GUI remains untouched, which avoids full-screen flicker on SPI LCDs.
    display_.fillRect(kWavePanelX + 5, kWavePanelY + 4, 112, 14,
                      kColorPanel);
    drawText(kWavePanelX + 7, kWavePanelY + 7, "MORPH PREVIEW",
             kColorText, kColorPanel, 1U);
    drawWaveformPlot();
}

bool SynthGui::morphAvailable() const {
    return (wavetable_.frameCount > 1U) && frameReady_[0] && frameReady_[1];
}

uint16_t SynthGui::waveformIndexFromX(int16_t x) const {
    x = clampCoordinate(x, kWavePlotX + 1,
                        kWavePlotX + kWavePlotWidth - 2);
    const int32_t numerator = static_cast<int32_t>(x - (kWavePlotX + 1)) *
        (kDrawSampleCount - 1U);
    return static_cast<uint16_t>(
        numerator / static_cast<int32_t>(kWavePlotWidth - 3));
}

int16_t SynthGui::amplitudeFromY(int16_t y) const {
    y = clampCoordinate(y, kWavePlotY + 1,
                        kWavePlotY + kWavePlotHeight - 2);
    const int32_t range = kWavePlotHeight - 3;
    const int32_t position = y - (kWavePlotY + 1);
    const int32_t amplitude = 32767 - ((position * 65535) / range);
    return static_cast<int16_t>(amplitude);
}

int16_t SynthGui::waveformXFromIndex(uint16_t index) const {
    return static_cast<int16_t>(
        kWavePlotX + 1 +
        (static_cast<int32_t>(index) * (kWavePlotWidth - 3)) /
        (kDrawSampleCount - 1U));
}

int16_t SynthGui::waveformYFromAmplitude(int16_t amplitude) const {
    const int32_t normalized = 32767 - static_cast<int32_t>(amplitude);
    return static_cast<int16_t>(
        kWavePlotY + 1 +
        (normalized * (kWavePlotHeight - 3)) / 65535);
}

uint16_t SynthGui::morphPositionFromX(int16_t x) const {
    x = clampCoordinate(x, kMorphTrackX,
                        kMorphTrackX + kMorphTrackWidth - 1);
    return static_cast<uint16_t>(
        (static_cast<uint32_t>(x - kMorphTrackX) * kMorphPositionMax) /
        (kMorphTrackWidth - 1));
}

} // namespace synthslate

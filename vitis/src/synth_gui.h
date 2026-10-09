#ifndef SYNTHSLATE_SYNTH_GUI_H
#define SYNTHSLATE_SYNTH_GUI_H

#include <stdint.h>

#include "ILI9488_Xil.h"
#include "synth_types.h"
#include "synth_waveform.h"

namespace synthslate {

// All callbacks are optional. Buffers are owned by the GUI and remain valid
// only for the duration documented by each callback.
struct GuiCallbacks {
    void *context;

    void (*waveformChanged)(
        const int16_t *waveform,
        uint16_t sampleCount,
        void *context);

    void (*envelopeChanged)(
        const EnvelopeSettings *envelope,
        void *context);

    // Uploads one already conditioned 2048-sample endpoint. Frame is 0 for A
    // and 1 for B. The PL performs interpolation after both are resident.
    bool (*uploadFrameToPl)(
        uint8_t frame,
        const int16_t *table,
        uint16_t sampleCount,
        const EnvelopeSettings *envelope,
        void *context);

    // Changes only the PL interpolation target. No table data is transferred.
    bool (*setMorphOnPl)(uint16_t position, void *context);

    bool (*auditionChanged)(bool enabled, void *context);

    // SD-card hooks. Slot is zero based; the filenames are preset1.wav through
    // preset5.wav in the supplied FatFs backend.
    bool (*presetExists)(uint8_t slot, void *context);
    bool (*presetLoad)(
        uint8_t slot,
        WavetableData *wavetable,
        void *context);
    bool (*presetSave)(
        uint8_t slot,
        const WavetableData *wavetable,
        void *context);

    // Used for UART status now that the lower screen row becomes the morph
    // slider whenever a multi-frame wavetable is active.
    void (*statusChanged)(const char *message, void *context);
};

class SynthGui {
public:
    explicit SynthGui(ILI9488 &display);

    // Call only after ILI9488::init() and setRotation(1).
    void begin();

    // Coordinates must already be calibrated landscape screen coordinates:
    // x=0..479, y=0..319. Call on both press and release transitions.
    void handleTouch(int16_t x, int16_t y, bool pressed);

    void setCallbacks(const GuiCallbacks &callbacks);
    void forceApply();
    void setPlReady(bool ready);
    void setStatus(const char *message);

    const int16_t *drawnWaveform() const {
        return editWaveforms_[activeFrame_];
    }
    const int16_t *displayedWaveform() const {
        return showMorphPreview_ ? previewWaveform_ :
                                   editWaveforms_[activeFrame_];
    }
    const int16_t *frameWaveform(uint8_t frame) const {
        return (frame < 2U) ? editWaveforms_[frame] : 0;
    }
    const int16_t *conditionedTable() const {
        return wavetable_.frames[activeFrame_];
    }
    const WavetableData &wavetable() const { return wavetable_; }
    const EnvelopeSettings &envelope() const { return envelope_; }
    uint8_t selectedPreset() const { return selectedPreset_; }
    uint8_t activeDrawFrame() const { return activeFrame_; }
    uint16_t morphPosition() const { return morphPosition_; }
    bool auditionEnabled() const { return auditionEnabled_; }
    DrawingTool drawingTool() const { return drawingTool_; }
    SpanMode spanMode() const { return spanMode_; }
    bool showingMorphPreview() const { return showMorphPreview_; }

private:
    enum TouchTarget {
        TARGET_NONE,
        TARGET_WAVEFORM,
        TARGET_FRAME_A,
        TARGET_FRAME_B,
        TARGET_DRAW_TOOL,
        TARGET_SPAN_MODE,
        TARGET_ATTACK,
        TARGET_DECAY,
        TARGET_SUSTAIN,
        TARGET_RELEASE,
        TARGET_PRESET_1,
        TARGET_PRESET_2,
        TARGET_PRESET_3,
        TARGET_PRESET_4,
        TARGET_PRESET_5,
        TARGET_AUDITION,
        TARGET_CLEAR,
        TARGET_SAVE,
        TARGET_MORPH
    };

    ILI9488 &display_;
    GuiCallbacks callbacks_;
    EnvelopeSettings envelope_;
    WavetableData wavetable_;
    int16_t editWaveforms_[2][kDrawSampleCount];
    int16_t previewWaveform_[kDrawSampleCount];

    static const uint16_t kMaxStrokePoints = 1024U;
    StrokePoint strokePoints_[kMaxStrokePoints];
    uint16_t strokePointCount_;

    bool presetAvailable_[5];
    bool frameReady_[2];
    bool frameOrthogonal_[2];
    uint8_t activeFrame_;
    uint8_t selectedPreset_;
    uint16_t morphPosition_;
    DrawingTool drawingTool_;
    SpanMode spanMode_;
    bool begun_;
    bool plReady_;
    bool auditionEnabled_;
    bool previousPressed_;
    TouchTarget activeTarget_;
    bool showMorphPreview_;
    uint16_t lastMorphPreviewBucket_;

    bool strokeHasPoint_;
    int16_t strokeLastX_;
    int16_t strokeLastY_;

    char status_[64];

    void drawWholeScreen();
    void drawHeader();
    void drawWaveformPanel();
    void drawWaveformGrid();
    void drawWaveformPlot();
    void drawWaveformTrace();
    void drawFrameTabs();
    void drawEnvelopePanel();
    void drawEnvelopeSlider(uint8_t index);
    void drawBottomControls();
    void drawPresetButton(uint8_t slot);
    void drawStatusArea();
    void drawMorphSlider();

    void drawText(
        int16_t x,
        int16_t y,
        const char *text,
        uint16_t foreground,
        uint16_t background,
        uint8_t size);
    void drawCenteredText(
        int16_t x,
        int16_t y,
        int16_t width,
        int16_t height,
        const char *text,
        uint16_t foreground,
        uint16_t background,
        uint8_t size);
    void drawButton(
        int16_t x,
        int16_t y,
        int16_t width,
        int16_t height,
        const char *text,
        bool selected,
        uint16_t accent);

    TouchTarget hitTest(int16_t x, int16_t y) const;
    void beginWaveformStroke(int16_t x, int16_t y);
    void updateWaveformStroke(int16_t x, int16_t y);
    void finishWaveformStroke();
    void selectDrawFrame(uint8_t frame);
    void toggleDrawingTool();
    void toggleSpanMode();
    void collapseToEditableEndpoints();
    void updateEnvelopeFromTouch(TouchTarget target, int16_t y);
    void updateMorphFromTouch(int16_t x);
    void handleButton(TouchTarget target);

    void clearWaveform();
    void saveSelectedPreset();
    void toggleAudition();
    void recallPreset(uint8_t slot);
    void refreshPresetAvailability();
    void notifyWaveformChanged();
    void notifyEnvelopeChanged();
    bool uploadFrame(uint8_t frame);
    bool uploadAllEndpoints(bool reportStatus);
    bool setPlMorph(bool reportStatus);
    void appendStrokePoint(uint16_t index, int16_t amplitude);
    void refreshMorphPreview(bool force);
    bool morphAvailable() const;

    uint16_t waveformIndexFromX(int16_t x) const;
    int16_t amplitudeFromY(int16_t y) const;
    int16_t waveformXFromIndex(uint16_t index) const;
    int16_t waveformYFromAmplitude(int16_t amplitude) const;
    uint16_t morphPositionFromX(int16_t x) const;
};

} // namespace synthslate

#endif // SYNTHSLATE_SYNTH_GUI_H

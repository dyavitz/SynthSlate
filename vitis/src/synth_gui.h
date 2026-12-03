/*
 * Declares the touchscreen interface and its application callbacks.
 *
 * SynthGui stores the endpoint waveforms, drawing settings and control state.
 * Its callbacks receive waveform data and parameter changes when the user
 * completes a drawing or moves a control.
 */

#ifndef SYNTHSLATE_SYNTH_GUI_H
#define SYNTHSLATE_SYNTH_GUI_H

#include <stdint.h>

#include "ILI9488_Xil.h"
#include "synth_plot.h"
#include "synth_radial_follow.h"
#include "synth_types.h"
#include "synth_waveform.h"

namespace synthslate {

struct GuiCallbacks {
    // Application data forwarded to each callback.
    void *context;

    /*
     * Services queued input during plot calculation. GUI changes are deferred
     * until rendering returns so the callback cannot start another redraw.
     */
    void (*serviceInput)();

    /*
     * Receives the selected 256-point editor waveform.
     */
    void (*waveformChanged)(
        const int16_t *waveform,
        uint16_t sampleCount,
        void *context);

    /*
     * Applies ADSR settings and returns the hardware update result.
     */
    bool (*envelopeChanged)(
        const EnvelopeSettings *envelope,
        void *context);

    /*
     * Uploads endpoint 0 (A) or 1 (B) from 2048 processed samples.
     * The GUI can update the sample buffer after the callback returns.
     */
    bool (*uploadFrameToPl)(
        uint8_t frame,
        const int16_t *table,
        uint16_t sampleCount,
        const EnvelopeSettings *envelope,
        void *context);

    /*
     * Sends the 16-bit morph target to the FPGA.
     */
    bool (*setMorphOnPl)(uint16_t position, void *context);

    /*
     * Requests a velocity-response change and returns its result.
     */
    bool (*velocityChanged)(bool enabled, void *context);

    /*
     * Starts or stops the PLAY note and returns the request result.
     */
    bool (*auditionChanged)(bool enabled, void *context);

    /*
     * Reports whether the file for slot 0..4 exists.
     */
    bool (*presetExists)(uint8_t slot, void *context);

    /*
     * Reads a preset into the supplied waveform-data structure.
     */
    bool (*presetLoad)(
        uint8_t slot,
        WavetableData *wavetable,
        void *context);

    /*
     * Writes the supplied waveform frames to a preset slot.
     */
    bool (*presetSave)(
        uint8_t slot,
        const WavetableData *wavetable,
        void *context);

    /*
     * Receives the current interface status text.
     */
    void (*statusChanged)(const char *message, void *context);
};

class SynthGui {
public:

    /*
     * Initializes the editing buffers and control state for the supplied
     * display. begin() draws the interface after hardware initialization.
     */
    explicit SynthGui(ILI9488 &display);

    /*
     * Loads the preset-availability indicators and draws the initial
     * interface in landscape orientation.
     */
    void begin();

    /*
     * Processes a calibrated press, movement or release. The target is
     * selected when the press begins. Drawing is processed and uploaded when
     * the release event arrives.
     */
    void handleTouch(int16_t x, int16_t y, bool pressed);

    /*
     * Copies the callback table used for FPGA controls, preset access and
     * status messages.
     */
    void setCallbacks(const GuiCallbacks &callbacks);

    /*
     * Uploads the current A/B endpoints and morph setting through the
     * registered hardware callbacks.
     */
    void forceApply();

    /*
     * Updates the velocity button to match the supplied enabled state.
     */
    void setVelocityState(bool enabled);

    /*
     * Applies a MIDI morph target through the common morph update path.
     * Resets the remembered touchscreen step so the next slider movement can
     * change the target.
     */
    void setMidiMorphPosition(uint16_t position);

    /*
     * Advances short display transfers and starts pending morph previews at
     * the configured refresh interval. The main loop calls this between input
     * checks. Multiple target changes share the latest pending preview.
     */
    void serviceMorphPreview();

    /*
     * Stores a bounded status string and passes it to the status callback.
     * The footer also displays the message when the morph slider is unavailable.
     */
    void setStatus(const char *message);

    /*
     * Returns the selected endpoint's 256-point editor array. Drawing or
     * preset recall updates the contents of this array.
     */
    const int16_t *drawnWaveform() const {
        return editWaveforms_[activeFrame_];
    }

    /*
     * Returns the 256-point waveform used by the current plot. This is
     * the active morph preview or the selected endpoint.
     */
    const int16_t *displayedWaveform() const {
        return showMorphPreview_ ? previewWaveform_ :
                                   editWaveforms_[activeFrame_];
    }

    /*
     * Returns the editor array for endpoint 0 (A) or 1 (B). An invalid
     * endpoint index returns a null pointer.
     */
    const int16_t *frameWaveform(uint8_t frame) const {
        return (frame < 2U) ? editWaveforms_[frame] : 0;
    }

    /*
     * Returns the 2048-sample frame at the active editor index in the
     * stored wavetable. An imported table retains its original frame ordering.
     */
    const int16_t *conditionedTable() const {
        return wavetable_.frames[activeFrame_];
    }

    /*
     * Returns a reference to the full processor-side wavetable, including
     * all retained imported frames.
     */
    const WavetableData &wavetable() const { return wavetable_; }

    /*
     * Returns the current ADSR settings in milliseconds and sustain percent.
     */
    const EnvelopeSettings &envelope() const { return envelope_; }

    /*
     * Returns the selected preset slot, numbered 0..4.
     */
    uint8_t selectedPreset() const { return selectedPreset_; }

    /*
     * Returns the selected editing endpoint, 0 for A or 1 for B.
     */
    uint8_t activeDrawFrame() const { return activeFrame_; }

    /*
     * Returns the current morph target from 0..65535.
     */
    uint16_t morphPosition() const { return morphPosition_; }

    /*
     * Reports whether velocity response is enabled in the GUI state.
     */
    bool velocityEnabled() const { return velocityEnabled_; }

    /*
     * Reports whether the local PLAY note is enabled in the GUI state.
     */
    bool auditionEnabled() const { return auditionEnabled_; }

    /*
     * Returns the FREE or STEP setting used for drawing strokes.
     */
    DrawingTool drawingTool() const { return drawingTool_; }

    /*
     * Returns the FIT or ABS setting used to map a stroke across the cycle.
     */
    SpanMode spanMode() const { return spanMode_; }

    /*
     * Reports whether the plot is displaying an interpolated waveform.
     */
    bool showingMorphPreview() const { return showMorphPreview_; }

private:
    enum TouchTarget {
        TARGET_NONE,
        TARGET_WAVEFORM,
        TARGET_FRAME_A,
        TARGET_FRAME_B,
        TARGET_DRAW_TOOL,
        TARGET_SPAN_MODE,
        TARGET_VELOCITY,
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
    WaveformPlot plot_;
    RadialFollow strokeFollower_;
    GuiCallbacks callbacks_;
    EnvelopeSettings envelope_;
    uint8_t envelopePositions_[4];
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
    bool wavePanelDrawn_;
    bool velocityEnabled_;
    bool envelopeSynced_;
    bool auditionEnabled_;
    bool previousPressed_;
    TouchTarget activeTarget_;
    bool showMorphPreview_;
    bool morphPreviewPending_;
    bool morphIndicatorPending_;
    uint32_t lastMorphPreviewUs_;
    uint32_t lastMorphIndicatorUs_;
    uint16_t lastTouchMorphStep_;
    int16_t lastMorphKnobX_;
    int16_t lastMorphPercent_;

    bool strokeHasPoint_;
    bool strokePreviousMorphPreview_;
    int16_t strokeLastX_;
    int16_t strokeLastY_;

    char status_[64];

    /*
     * Draws the background and every interface panel from the current state.
     */
    void drawWholeScreen();

    /*
     * Draws the title and the drawing-tool and span-mode buttons.
     */
    void drawHeader();

    /*
     * Redraws the velocity button using its enabled state.
     */
    void drawVelocityButton();

    /*
     * Draws the panel background on first use, then updates its title, plot
     * and endpoint tabs. A supplied message replaces the title for stroke
     * feedback without covering the waveform or morph controls.
     */
    void drawWaveformPanel(const char *message = 0);

    /*
     * Clears the plot and draws its phase and amplitude reference lines.
     */
    void drawWaveformGrid();

    /*
     * Renders the plot in RAM and transfers its changed pixels to the LCD.
     */
    void drawWaveformPlot();

    /*
     * Builds the plot background, grid and selected trace in the RAM buffer.
     */
    void renderWaveformPlot();

    /*
     * Draws the selected waveform or morph preview. STEP endpoints use
     * horizontal segments and vertical transitions. Other traces connect samples
     * with straight line segments.
     */
    void drawWaveformTrace();

    /*
     * Draws the A/B tabs and highlights the selected endpoint.
     */
    void drawFrameTabs();

    /*
     * Draws the ADSR panel and its four controls.
     */
    void drawEnvelopePanel();

    /*
     * Redraws slider 0..3, including its value label and thumb position.
     */
    void drawEnvelopeSlider(uint8_t index);

    /*
     * Draws the five preset selectors and PLAY, CLEAR and SAVE buttons.
     */
    void drawBottomControls();

    /*
     * Draws one preset selector using its selected and file-available states.
     */
    void drawPresetButton(uint8_t slot);

    /*
     * Draws the footer status message or the available morph control.
     */
    void drawStatusArea();

    /*
     * Draws the complete morph track and initializes its indicator state.
     */
    void drawMorphSlider();

    /*
     * Updates the slider thumb and percentage for the current morph target.
     */
    void drawMorphIndicator();

    /*
     * Draws a string at the supplied position, size and foreground/background colors.
     */
    void drawText(
        int16_t x,
        int16_t y,
        const char *text,
        uint16_t foreground,
        uint16_t background,
        uint8_t size);

    /*
     * Centers a string within the supplied rectangle using fixed-font dimensions.
     */
    void drawCenteredText(
        int16_t x,
        int16_t y,
        int16_t width,
        int16_t height,
        const char *text,
        uint16_t foreground,
        uint16_t background,
        uint8_t size);

    /*
     * Draws a button with centered text, selection highlighting and an accent color.
     */
    void drawButton(
        int16_t x,
        int16_t y,
        int16_t width,
        int16_t height,
        const char *text,
        bool selected,
        uint16_t accent);

    /*
     * Returns the control containing the supplied screen coordinates.
     * TARGET_NONE indicates that the point lies outside the controls.
     */
    TouchTarget hitTest(int16_t x, int16_t y) const;

    /*
     * Starts a replacement drawing on the selected endpoint and resets
     * the recorded point list. Imported tables are reduced to editable A/B
     * endpoints when drawing begins.
     */
    void beginWaveformStroke(int16_t x, int16_t y);

    /*
     * Filters FREE positions with the radial follower, then records and draws
     * the resulting point. STEP uses the calibrated position directly.
     */
    void updateWaveformStroke(int16_t x, int16_t y);

    /*
     * Records a plot position and draws its connecting segment. Repeated FREE
     * positions are skipped while radial following is enabled.
     */
    void recordWaveformPoint(int16_t x, int16_t y);

    /*
     * Includes the final accepted FREE position and builds the cycle. Rejected
     * strokes restore the previous plot and retain the current sound and
     * preset. Accepted strokes are conditioned, phase-aligned, redrawn and
     * uploaded, then morph moves to the endpoint that was drawn.
     */
    void finishWaveformStroke();

    /*
     * Selects A or B for editing and displays its waveform. The current
     * morph target is retained.
     */
    void selectDrawFrame(uint8_t frame);

    /*
     * Switches FREE/STEP for subsequent strokes and updates the header.
     */
    void toggleDrawingTool();

    /*
     * Switches FIT/ABS for subsequent strokes and updates the header.
     */
    void toggleSpanMode();

    /*
     * Copies an imported table's last frame into slot 1 and reduces the
     * frame count to two, producing the A/B pair used for editing.
     */
    void collapseToEditableEndpoints();

    /*
     * Maps a vertical slider position to an ADSR setting and sends changed
     * parameters. Attack, decay and release use the nonlinear time mapping.
     * Sustain uses a linear percentage.
     */
    void updateEnvelopeFromTouch(TouchTarget target, int16_t y);

    /*
     * Maps a horizontal slider position to the configured morph steps
     * and applies a changed value.
     */
    void updateMorphFromTouch(int16_t x);

    /*
     * Updates an available A/B morph target, sends its coefficient and
     * schedules the indicator and waveform at their display refresh intervals.
     */
    void applyMorphPosition(uint16_t position);

    /*
     * Calls the action associated with a button selected by touch.
     */
    void handleButton(TouchTarget target);

    /*
     * Zeros the selected endpoint's editor and playback samples, redraws
     * the waveform and uploads the cleared endpoint.
     */
    void clearWaveform();

    /*
     * Saves the current waveform frames to the selected slot and updates
     * the slot indicator after a successful write.
     */
    void saveSelectedPreset();

    /*
     * Requests a change to the local PLAY state and updates the control
     * when the callback accepts it.
     */
    void toggleAudition();

    /*
     * Requests the opposite velocity-response setting and updates the
     * button when the callback accepts the change.
     */
    void toggleVelocity();

    /*
     * Selects a slot and loads it into a temporary table. A valid table
     * is conditioned, phase aligned, displayed and uploaded. An empty slot remains
     * selected as the destination for SAVE.
     */
    void recallPreset(uint8_t slot);

    /*
     * Updates the five preset-file indicators through the existence callback.
     */
    void refreshPresetAvailability();

    /*
     * Passes the selected 256-point editor array to the waveform observer callback.
     */
    void notifyWaveformChanged();

    /*
     * Passes the current envelope to its callback and returns the result.
     * An unset callback returns true.
     */
    bool notifyEnvelopeChanged();

    /*
     * Uploads endpoint A or B through the hardware callback. A selects
     * the first stored frame and B selects the last. A single-frame table uses
     * that frame for both endpoints.
     */
    bool uploadFrame(uint8_t frame);

    /*
     * Uploads A, B and the morph target in sequence. Returns true when
     * each step succeeds, with an optional status message for the complete operation.
     */
    bool uploadAllEndpoints(bool reportStatus);

    /*
     * Passes the current target to the morph callback and returns its result.
     * An unset callback returns true.
     */
    bool setPlMorph();

    /*
     * Adds a phase index and amplitude to the stroke. When the point buffer
     * is full, older interior points are thinned to make space for new samples.
     */
    void appendStrokePoint(uint16_t index, int16_t amplitude);

    /*
     * Blends the endpoint editor arrays at the current target and prepares
     * the resulting plot for incremental transfer to the display.
     */
    void refreshMorphPreview();

    /*
     * Returns true when the table contains multiple frames and both
     * endpoint-ready flags are set.
     */
    bool morphAvailable() const;

    /*
     * Converts a plot x coordinate into a bounded phase index from 0..255.
     */
    uint16_t waveformIndexFromX(int16_t x) const;

    /*
     * Converts a plot y coordinate into signed amplitude, with positive values upward.
     */
    int16_t amplitudeFromY(int16_t y) const;

    /*
     * Converts an editor phase index into a plot x coordinate.
     */
    int16_t waveformXFromIndex(uint16_t index) const;

    /*
     * Converts signed amplitude into a plot y coordinate.
     */
    int16_t waveformYFromAmplitude(int16_t amplitude) const;

    /*
     * Converts a slider x coordinate into a morph target from 0..65535.
     */
    uint16_t morphPositionFromX(int16_t x) const;
};

}

#endif

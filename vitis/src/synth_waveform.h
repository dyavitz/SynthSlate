#ifndef SYNTHSLATE_SYNTH_WAVEFORM_H
#define SYNTHSLATE_SYNTH_WAVEFORM_H

#include <stdint.h>

namespace synthslate {

static const uint16_t kDrawSampleCount = 256U;
static const uint16_t kPlTableSampleCount = 2048U;
static const uint16_t kMaxWavetableFrames = 256U;
static const uint16_t kMorphPositionMax = 65535U;

enum DrawingTool {
    DRAW_TOOL_FREE = 0,
    DRAW_TOOL_STEP = 1
};

enum SpanMode {
    SPAN_MODE_FIT = 0,
    SPAN_MODE_ABS = 1
};

// One unfiltered stylus sample in editor coordinates. Index 0..255 is the
// horizontal phase position and amplitude is the signed vertical value.
struct StrokePoint {
    uint16_t index;
    int16_t amplitude;
};

// One complete Serum-style wavetable. Frames are consecutive 2048-sample,
// signed, mono cycles. Keeping the active table in PS DDR lets an imported
// preset contain many frames without consuming additional PL BRAM.
struct WavetableData {
    uint16_t frameCount;
    int16_t frames[kMaxWavetableFrames][kPlTableSampleCount];
};

// Creates a quiet, periodic triangle wave that makes the GUI useful before
// the touch driver is connected.
void makeDefaultWaveform(int16_t waveform[kDrawSampleCount]);

// Converts an ordered stylus path into the 256-point editor waveform.
// FREE uses straight segments and post-stroke edge-aware smoothing. STEP
// applies a sustained-direction axis lock to the complete gesture, then
// produces only horizontal holds and vertical jumps. STEP deliberately
// bypasses amplitude smoothing. Both modes are processed only after release.
// FIT stretches the visited horizontal extent across the complete cycle;
// ABS preserves absolute screen phase and defines untouched samples as zero.
// This function is intended to run only after release, never in the touch
// sampling loop.
bool buildEditorWaveform(
    const StrokePoint *points,
    uint16_t pointCount,
    DrawingTool tool,
    SpanMode span,
    int16_t waveform[kDrawSampleCount]);

// Converts the 256 GUI samples into the fixed 2048-sample PL wavetable.
// Processing is deterministic and integer-only:
//   1. circular median-of-three touch-spike rejection,
//   2. circular linear interpolation for FREE or zero-order hold for STEP,
//   3. DC removal,
//   4. conservative normalization to 75% of signed 16-bit peak, and
//   5. a localized smoothstep bridge only when the loop boundary jumps.
void conditionWaveform(
    const int16_t waveform[kDrawSampleCount],
    int16_t table[kPlTableSampleCount],
    bool preserveHardEdges = false);

// Makes an imported 2048-sample frame safe without normalizing quiet content
// upward: remove DC, bridge only a large loop seam, and attenuate peaks above
// the same 75% limit used for hand-drawn waves.
void sanitizeImportedFrame(int16_t table[kPlTableSampleCount]);

// Circularly rotates candidate to maximize positive correlation with
// reference. Both shapes remain otherwise unchanged. Returns the applied
// shift in 2048-sample units.
uint16_t alignFramePhase(
    const int16_t reference[kPlTableSampleCount],
    int16_t candidate[kPlTableSampleCount]);

// Aligns every frame after frame zero to its predecessor.
void alignWavetablePhases(WavetableData *wavetable);

// Produces the currently selected 2048-sample cycle. Position 0 selects the
// first frame, 65535 selects the last, and intermediate positions linearly
// interpolate adjacent frames.
void morphWavetable(
    const WavetableData &wavetable,
    uint16_t position,
    int16_t table[kPlTableSampleCount]);

// Creates a 256-point editor preview from a full PL frame.
void downsampleTableForEditor(
    const int16_t table[kPlTableSampleCount],
    int16_t waveform[kDrawSampleCount]);

// Produces the exact 256-point convex blend used for the GUI's live morph
// preview. Endpoints are exact at position 0 and 65535.
void blendEditorWaveforms(
    const int16_t left[kDrawSampleCount],
    const int16_t right[kDrawSampleCount],
    uint16_t position,
    int16_t output[kDrawSampleCount]);

// Utilities used by diagnostics and unit tests.
int32_t waveformMean(const int16_t *samples, uint16_t count);
uint16_t endpointDifference(const int16_t *samples, uint16_t count);
uint16_t maximumAdjacentDifference(const int16_t *samples, uint16_t count);

} // namespace synthslate

#endif // SYNTHSLATE_SYNTH_WAVEFORM_H

/*
 * Defines waveform data and the operations used to prepare it for playback.
 *
 * The editor uses 256 amplitude values per cycle. Playback and WAV storage use
 * 2048 samples per frame. A WavetableData object can store up to 256 frames in
 * the processor's DDR memory.
 */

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

struct StrokePoint {
    uint16_t index;
    int16_t amplitude;
};

struct WavetableData {
    uint16_t frameCount;
    int16_t frames[kMaxWavetableFrames][kPlTableSampleCount];
};

/*
 * Fills the 256-point editor buffer with the triangle waveform used
 * when the interface starts.
 */
void makeDefaultWaveform(int16_t waveform[kDrawSampleCount]);

/*
 * Converts a completed stylus stroke into a 256-point cycle. FREE joins
 * and smooths the points, while STEP produces horizontal levels and vertical
 * transitions. FREE/FIT requires at least three centerline crossings and
 * stretches the first-to-last interval into one cycle. Near-centerline endpoints
 * count as boundaries, and small zero-level jitters form one crossing.
 * STEP/FIT stretches the full stroke. ABS preserves horizontal position and
 * fills untouched positions with zero. Returns false for invalid input or an
 * incomplete FREE/FIT cycle, leaving the output unchanged in either case.
 */
bool buildEditorWaveform(
    const StrokePoint *points,
    uint16_t pointCount,
    DrawingTool tool,
    SpanMode span,
    int16_t waveform[kDrawSampleCount]);

/*
 * Converts the editor waveform into 2048 playback samples and removes
 * its mean DC offset. Peak normalization targets 75% of the signed 16-bit
 * range. FREE uses linear resampling and smooths a large cycle-boundary jump.
 * preserveHardEdges selects held-level STEP resampling and preserves its edges.
 */
void conditionWaveform(
    const int16_t waveform[kDrawSampleCount],
    int16_t table[kPlTableSampleCount],
    bool preserveHardEdges = false);

/*
 * Removes DC offset and smooths a large cycle-boundary jump in an
 * imported frame. Peaks above the drawing limit are attenuated. Samples
 * below that limit retain their level after DC and boundary processing.
 */
void sanitizeImportedFrame(int16_t table[kPlTableSampleCount]);

/*
 * Rotates candidate within its 2048-sample cycle to find the strongest
 * positive correlation with reference. Returns the rotation in sample
 * positions. Null inputs return zero.
 */
uint16_t alignFramePhase(
    const int16_t reference[kPlTableSampleCount],
    int16_t candidate[kPlTableSampleCount]);

/*
 * Aligns each frame with the preceding frame by rotating its samples.
 * Processing starts at frame 1 and updates the supplied wavetable in place.
 */
void alignWavetablePhases(WavetableData *wavetable);

/*
 * Creates a 2048-sample blend between adjacent frames in the supplied
 * wavetable. Position 0 selects the first frame, and 65535 selects the last.
 * Intermediate values select and blend the surrounding pair of frames.
 */
void morphWavetable(
    const WavetableData &wavetable,
    uint16_t position,
    int16_t table[kPlTableSampleCount]);

/*
 * Copies evenly spaced samples from a 2048-sample frame into a
 * 256-point waveform for display in the editor.
 */
void downsampleTableForEditor(
    const int16_t table[kPlTableSampleCount],
    int16_t waveform[kDrawSampleCount]);

/*
 * Blends two 256-point display waveforms at position 0..65535.
 * The first and last positions reproduce the left and right inputs exactly.
 */
void blendEditorWaveforms(
    const int16_t left[kDrawSampleCount],
    const int16_t right[kDrawSampleCount],
    uint16_t position,
    int16_t output[kDrawSampleCount]);

/*
 * Returns the integer mean of count samples using a wide accumulator.
 * A null pointer or zero count returns zero.
 */
int32_t waveformMean(const int16_t *samples, uint16_t count);

/*
 * Returns the absolute difference between the first and last samples.
 * A null pointer or fewer than two samples returns zero.
 */
uint16_t endpointDifference(const int16_t *samples, uint16_t count);

/*
 * Returns the largest step between consecutive samples, including
 * the last-to-first transition. A null or single-sample input returns zero.
 */
uint16_t maximumAdjacentDifference(const int16_t *samples, uint16_t count);

}

#endif

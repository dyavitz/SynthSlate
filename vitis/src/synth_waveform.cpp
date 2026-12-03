/*
 * Converts drawing strokes into periodic waveform samples.
 *
 * The processing includes curve smoothing, zero-crossing and span mapping,
 * STEP corners, DC removal, resampling and phase alignment between frames.
 */

#include "synth_waveform.h"

#include <string.h>

namespace synthslate {
namespace {

/*
 * Limits a widened sample calculation to the signed 16-bit range.
 */
static int16_t clampToInt16(int32_t value) {
    if (value > 32767) {
        return 32767;
    }
    if (value < -32768) {
        return -32768;
    }
    return static_cast<int16_t>(value);
}

/*
 * Calculates the magnitude of sample and coordinate differences.
 */
static int32_t absolute32(int32_t value) {
    return (value < 0) ? -value : value;
}

/*
 * Selects the middle of three amplitudes to reject a single-sample spike.
 */
static int16_t medianOfThree(int16_t a, int16_t b, int16_t c) {
    if (a > b) {
        const int16_t temporary = a;
        a = b;
        b = temporary;
    }
    if (b > c) {
        const int16_t temporary = b;
        b = c;
        c = temporary;
    }
    if (a > b) {
        b = a;
    }
    return b;
}

/*
 * Expresses amplitude changes in approximate screen-pixel units
 * so the STEP tool can compare horizontal and vertical movement.
 */
static int32_t stepCoordinateY(int16_t amplitude) {

    return static_cast<int32_t>(32767 - amplitude) >> 8;
}

enum StepAxis {
    STEP_AXIS_NONE = 0,
    STEP_AXIS_HORIZONTAL,
    STEP_AXIS_VERTICAL
};

/*
 * Adds a bounded phase/amplitude corner to the simplified STEP path.
 */
static void appendStepVertex(
    StrokePoint *vertices,
    uint16_t *vertexCount,
    uint16_t vertexCapacity,
    uint16_t index,
    int16_t amplitude) {
    if ((*vertexCount > 0U) &&
        (vertices[*vertexCount - 1U].index == index) &&
        (vertices[*vertexCount - 1U].amplitude == amplitude)) {
        return;
    }
    StrokePoint point = {index, amplitude};
    if (*vertexCount < vertexCapacity) {
        vertices[*vertexCount] = point;
        ++(*vertexCount);
    } else {
        vertices[vertexCapacity - 1U] = point;
    }
}

/*
 * Examines sustained stroke direction to select horizontal sections
 * and vertical transitions. Confirmed direction changes define the corners.
 */
static uint16_t simplifyStepStroke(
    const StrokePoint *points,
    uint16_t pointCount,
    StrokePoint *vertices,
    uint16_t vertexCapacity) {
    if ((points == 0) || (pointCount == 0U) ||
        (vertices == 0) || (vertexCapacity == 0U)) {
        return 0U;
    }

    static const int32_t kStartDistance = 10;
    static const int32_t kTurnDistance = 18;
    static const int32_t kMinimumDirectionalStep = 3;
    static const uint8_t kTurnSamples = 2U;
    static const int32_t kEndCorrection = 7;

    uint16_t vertexCount = 0U;
    appendStepVertex(vertices, &vertexCount, vertexCapacity,
                     points[0].index, points[0].amplitude);
    StepAxis axis = STEP_AXIS_NONE;
    uint16_t fixedIndex = points[0].index;
    int16_t fixedAmplitude = points[0].amplitude;
    uint16_t candidateStart = 0U;
    uint8_t candidateSamples = 0U;

    for (uint16_t i = 1U; i < pointCount; ++i) {
        const int32_t startDx = absolute32(
            static_cast<int32_t>(points[i].index) - points[0].index);
        const int32_t startDy = absolute32(
            stepCoordinateY(points[i].amplitude) -
            stepCoordinateY(points[0].amplitude));
        if (axis == STEP_AXIS_NONE) {
            if ((startDx < kStartDistance) && (startDy < kStartDistance)) {
                continue;
            }
            axis = (startDx >= startDy)
                ? STEP_AXIS_HORIZONTAL : STEP_AXIS_VERTICAL;
            candidateSamples = 0U;
        }

        const int32_t sampleDx = absolute32(
            static_cast<int32_t>(points[i].index) - points[i - 1U].index);
        const int32_t sampleDy = absolute32(
            stepCoordinateY(points[i].amplitude) -
            stepCoordinateY(points[i - 1U].amplitude));
        const bool pointsTowardVertical =
            (sampleDy >= kMinimumDirectionalStep) &&
            (sampleDy >= (sampleDx * 2));
        const bool pointsTowardHorizontal =
            (sampleDx >= kMinimumDirectionalStep) &&
            (sampleDx >= (sampleDy * 2));

        if (axis == STEP_AXIS_HORIZONTAL) {
            if (pointsTowardVertical) {
                if (candidateSamples == 0U) {
                    candidateStart = static_cast<uint16_t>(i - 1U);
                }
                if (candidateSamples < 255U) {
                    ++candidateSamples;
                }
                const int32_t turnDx = absolute32(
                    static_cast<int32_t>(points[i].index) -
                    points[candidateStart].index);
                const int32_t turnDy = absolute32(
                    stepCoordinateY(points[i].amplitude) -
                    stepCoordinateY(points[candidateStart].amplitude));
                if (((candidateSamples >= kTurnSamples) ||
                     (turnDy >= (kTurnDistance * 2))) &&
                    (turnDy >= kTurnDistance) &&
                    (turnDy >= (turnDx * 2))) {
                    const uint16_t cornerIndex = points[i].index;
                    appendStepVertex(vertices, &vertexCount, vertexCapacity,
                                     cornerIndex, fixedAmplitude);
                    fixedIndex = cornerIndex;
                    axis = STEP_AXIS_VERTICAL;
                    candidateSamples = 0U;
                }
            } else if ((sampleDx >= kMinimumDirectionalStep) ||
                       (sampleDy >= kMinimumDirectionalStep)) {
                candidateSamples = 0U;
            }
        } else {
            if (pointsTowardHorizontal) {
                if (candidateSamples == 0U) {
                    candidateStart = static_cast<uint16_t>(i - 1U);
                }
                if (candidateSamples < 255U) {
                    ++candidateSamples;
                }
                const int32_t turnDx = absolute32(
                    static_cast<int32_t>(points[i].index) -
                    points[candidateStart].index);
                const int32_t turnDy = absolute32(
                    stepCoordinateY(points[i].amplitude) -
                    stepCoordinateY(points[candidateStart].amplitude));
                if (((candidateSamples >= kTurnSamples) ||
                     (turnDx >= (kTurnDistance * 2))) &&
                    (turnDx >= kTurnDistance) &&
                    (turnDx >= (turnDy * 2))) {
                    const int16_t cornerAmplitude = points[i].amplitude;
                    appendStepVertex(vertices, &vertexCount, vertexCapacity,
                                     fixedIndex, cornerAmplitude);
                    fixedAmplitude = cornerAmplitude;
                    axis = STEP_AXIS_HORIZONTAL;
                    candidateSamples = 0U;
                }
            } else if ((sampleDx >= kMinimumDirectionalStep) ||
                       (sampleDy >= kMinimumDirectionalStep)) {
                candidateSamples = 0U;
            }
        }
    }

    const StrokePoint &last = points[pointCount - 1U];
    if (axis == STEP_AXIS_NONE) {
        appendStepVertex(vertices, &vertexCount, vertexCapacity,
                         last.index, points[0].amplitude);
        appendStepVertex(vertices, &vertexCount, vertexCapacity,
                         last.index, last.amplitude);
    } else if (axis == STEP_AXIS_HORIZONTAL) {
        appendStepVertex(vertices, &vertexCount, vertexCapacity,
                         last.index, fixedAmplitude);
        const int32_t endDy = absolute32(
            stepCoordinateY(last.amplitude) - stepCoordinateY(fixedAmplitude));
        if (endDy >= kEndCorrection) {
            appendStepVertex(vertices, &vertexCount, vertexCapacity,
                             last.index, last.amplitude);
        }
    } else {
        appendStepVertex(vertices, &vertexCount, vertexCapacity,
                         fixedIndex, last.amplitude);
        const int32_t endDx = absolute32(
            static_cast<int32_t>(last.index) - fixedIndex);
        if (endDx >= kEndCorrection) {
            appendStepVertex(vertices, &vertexCount, vertexCapacity,
                             last.index, last.amplitude);
        }
    }
    return vertexCount;
}

/*
 * Applies a median pass followed by two edge-aware weighted passes
 * after release. Large amplitude differences reduce averaging across
 * sharp transitions.
 */
static void smoothFreehand(int16_t waveform[kDrawSampleCount]) {

    int16_t first[kDrawSampleCount];
    int16_t second[kDrawSampleCount];
    for (uint16_t i = 0U; i < kDrawSampleCount; ++i) {
        const uint16_t left = (i == 0U) ? 0U : static_cast<uint16_t>(i - 1U);
        const uint16_t right = (i + 1U >= kDrawSampleCount)
            ? static_cast<uint16_t>(kDrawSampleCount - 1U)
            : static_cast<uint16_t>(i + 1U);
        first[i] = medianOfThree(
            waveform[left], waveform[i], waveform[right]);
    }

    static const int8_t offsets[5] = {-2, -1, 0, 1, 2};
    static const int16_t weights[5] = {1, 2, 4, 2, 1};
    static const int32_t kEdgeThreshold = 4096;
    for (uint8_t pass = 0U; pass < 2U; ++pass) {
        const int16_t *source = (pass == 0U) ? first : second;
        int16_t *destination = (pass == 0U) ? second : first;
        for (uint16_t i = 0U; i < kDrawSampleCount; ++i) {
            const int32_t center = source[i];
            int64_t sum = 0;
            int32_t totalWeight = 0;
            for (uint8_t tap = 0U; tap < 5U; ++tap) {
                int32_t index = static_cast<int32_t>(i) + offsets[tap];
                if (index < 0) {
                    index = 0;
                } else if (index >= kDrawSampleCount) {
                    index = kDrawSampleCount - 1U;
                }
                const int32_t value = source[index];
                if ((tap == 2U) ||
                    (absolute32(value - center) <= kEdgeThreshold)) {
                    sum += static_cast<int64_t>(value) * weights[tap];
                    totalWeight += weights[tap];
                }
            }
            destination[i] = clampToInt16(static_cast<int32_t>(
                sum / totalWeight));
        }
    }

    memcpy(waveform, first, sizeof(first));
}

/*
 * Finds the first and last centerline crossings in the smoothed stroke and
 * requires at least three. A change of side is confirmed after the curve reaches
 * 1024 amplitude units from zero. Centerline endpoints can open or close the cycle.
 */
static bool findFreeFitCycle(
    const int16_t samples[kDrawSampleCount],
    uint32_t *startQ16,
    uint32_t *endQ16) {
    static const int32_t kCrossingHysteresis = 1024;
    uint32_t firstCrossingQ16 = 0U;
    uint32_t lastCrossingQ16 = 0U;
    uint16_t count = 0U;
    int8_t confirmedSide = 0;
    int8_t previousSide = 0;
    uint16_t previousIndex = 0U;
    uint16_t firstNonzero = 0U;
    uint32_t candidateQ16 = 0U;
    bool candidatePending = false;

    for (uint16_t i = 0U; i < kDrawSampleCount; ++i) {
        const int32_t value = samples[i];
        const int8_t side = (value > 0) ? 1 : ((value < 0) ? -1 : 0);
        if (side != 0) {
            if (previousSide == 0) {
                firstNonzero = i;
            } else if (side != previousSide) {
                if (i > previousIndex + 1U) {
                    // A flat run at zero has one crossing at its midpoint.
                    candidateQ16 =
                        static_cast<uint32_t>(previousIndex + i) << 15;
                } else {
                    const uint32_t distance = static_cast<uint32_t>(
                        absolute32(value - samples[previousIndex]));
                    candidateQ16 =
                        (static_cast<uint32_t>(previousIndex) << 16) +
                        ((static_cast<uint32_t>(
                            absolute32(samples[previousIndex])) << 16) /
                         distance);
                }
                candidatePending = (confirmedSide != 0) &&
                                   (side != confirmedSide);
            }
            previousSide = side;
            previousIndex = i;
        }

        const int8_t strongSide = (value >= kCrossingHysteresis) ? 1 :
            ((value <= -kCrossingHysteresis) ? -1 : 0);
        if (strongSide == 0 || strongSide == confirmedSide) {
            continue;
        }
        if (confirmedSide == 0) {
            if (samples[0] == 0 && firstNonzero > 0U) {
                firstCrossingQ16 =
                    static_cast<uint32_t>(firstNonzero - 1U) << 16;
                lastCrossingQ16 = firstCrossingQ16;
                ++count;
            }
        } else if (candidatePending) {
            if (count == 0U) {
                firstCrossingQ16 = candidateQ16;
            }
            lastCrossingQ16 = candidateQ16;
            ++count;
        }
        confirmedSide = strongSide;
        candidatePending = false;
    }

    if (confirmedSide != 0 &&
        samples[kDrawSampleCount - 1U] == 0) {
        lastCrossingQ16 = candidatePending ? candidateQ16 :
            (static_cast<uint32_t>(previousIndex + 1U) << 16);
        ++count;
    }
    if (count < 3U || lastCrossingQ16 <= firstCrossingQ16) {
        return false;
    }
    *startQ16 = firstCrossingQ16;
    *endQ16 = lastCrossingQ16;
    return true;
}

/*
 * Stretches the first-to-last crossing interval into one periodic cycle.
 * Fractional positions keep the crop on the centerline between touch samples.
 */
static bool fitFreehandCycle(
    const int16_t samples[kDrawSampleCount],
    int16_t waveform[kDrawSampleCount]) {
    uint32_t startQ16;
    uint32_t endQ16;
    if (!findFreeFitCycle(samples, &startQ16, &endQ16)) {
        return false;
    }

    const uint32_t spanQ16 = endQ16 - startQ16;
    for (uint16_t i = 0U; i < kDrawSampleCount; ++i) {
        // The closing zero is the next cycle's first sample.
        const uint32_t positionQ16 = startQ16 + static_cast<uint32_t>(
            (static_cast<uint64_t>(i) * spanQ16) / kDrawSampleCount);
        const uint16_t left = static_cast<uint16_t>(positionQ16 >> 16);
        const uint16_t fraction =
            static_cast<uint16_t>(positionQ16 & 0xFFFFU);
        const int32_t delta = samples[left + 1U] - samples[left];
        waveform[i] = clampToInt16(samples[left] + static_cast<int32_t>(
            (static_cast<int64_t>(delta) * fraction) >> 16));
    }
    waveform[0] = 0;
    return true;
}

/*
 * Calculates the cycle mean with a wide sum and subtracts the rounded
 * mean from every sample.
 */
static void removeDc(int16_t table[kPlTableSampleCount]) {
    int64_t sum = 0;
    for (uint16_t i = 0; i < kPlTableSampleCount; ++i) {
        sum += table[i];
    }

    const int32_t mean = (sum >= 0)
        ? static_cast<int32_t>((sum + (kPlTableSampleCount / 2)) /
                               kPlTableSampleCount)
        : static_cast<int32_t>((sum - (kPlTableSampleCount / 2)) /
                               kPlTableSampleCount);

    for (uint16_t i = 0; i < kPlTableSampleCount; ++i) {
        table[i] = clampToInt16(static_cast<int32_t>(table[i]) - mean);
    }
}

/*
 * Scales a nonzero drawing toward the configured peak amplitude.
 */
static void normalize(int16_t table[kPlTableSampleCount]) {
    int32_t peak = 0;
    for (uint16_t i = 0; i < kPlTableSampleCount; ++i) {
        const int32_t magnitude = absolute32(table[i]);
        if (magnitude > peak) {
            peak = magnitude;
        }
    }

    if (peak == 0) {
        return;
    }

    static const int32_t kTargetPeak = 24576;
    for (uint16_t i = 0; i < kPlTableSampleCount; ++i) {
        const int64_t scaled = static_cast<int64_t>(table[i]) * kTargetPeak;
        table[i] = clampToInt16(static_cast<int32_t>(scaled / peak));
    }
}

/*
 * Reduces amplitude when the imported cycle exceeds the peak limit.
 */
static void limitPeak(int16_t table[kPlTableSampleCount]) {
    int32_t peak = 0;
    for (uint16_t i = 0; i < kPlTableSampleCount; ++i) {
        const int32_t magnitude = absolute32(table[i]);
        if (magnitude > peak) {
            peak = magnitude;
        }
    }

    static const int32_t kTargetPeak = 24576;
    if (peak <= kTargetPeak) {
        return;
    }

    for (uint16_t i = 0; i < kPlTableSampleCount; ++i) {
        const int64_t scaled = static_cast<int64_t>(table[i]) * kTargetPeak;
        table[i] = clampToInt16(static_cast<int32_t>(scaled / peak));
    }
}

/*
 * Detects a large final-to-first sample jump and connects nearby
 * anchor points with a smoothstep curve. Small boundary jumps retain
 * their existing samples.
 */
static void bridgeLargeLoopDiscontinuity(
    int16_t table[kPlTableSampleCount]) {

    static const int32_t kBridgeThreshold = 1310;
    const int32_t wrapStep = absolute32(
        static_cast<int32_t>(table[0]) - table[kPlTableSampleCount - 1U]);
    if (wrapStep <= kBridgeThreshold) {
        return;
    }

    static const uint16_t kHalfWidth = 64U;
    static const uint16_t kIntervals = (2U * kHalfWidth) + 1U;
    const uint16_t leftIndex =
        static_cast<uint16_t>(kPlTableSampleCount - kHalfWidth - 1U);
    const int32_t left = table[leftIndex];
    const int32_t right = table[kHalfWidth];
    const int32_t delta = right - left;

    for (uint16_t step = 1U; step <= kIntervals; ++step) {
        const int64_t t =
            (static_cast<int64_t>(step) * 32768) / kIntervals;
        const int64_t t2 = (t * t) >> 15;
        const int64_t t3 = (t2 * t) >> 15;
        const int64_t smooth = (3 * t2) - (2 * t3);
        const uint16_t index = static_cast<uint16_t>(
            (leftIndex + step) % kPlTableSampleCount);
        table[index] = clampToInt16(
            left + static_cast<int32_t>((delta * smooth) >> 15));
    }
}

}

/*
 * Generates the default triangle with integer amplitude calculations.
 */
void makeDefaultWaveform(int16_t waveform[kDrawSampleCount]) {

    for (uint16_t i = 0; i < kDrawSampleCount; ++i) {
        int32_t value;
        if (i < 64U) {
            value = static_cast<int32_t>(i) * 512;
        } else if (i < 192U) {
            value = 32767 - static_cast<int32_t>(i - 64U) * 512;
        } else {
            value = -32768 + static_cast<int32_t>(i - 192U) * 512;
        }
        waveform[i] = clampToInt16(value);
    }
}

/*
 * Converts the completed point list using the selected tool and span. STEP
 * simplifies the gesture into corners. FREE smooths the connected trace, then
 * FIT crops it between the first and last confirmed zero crossings.
 */
bool buildEditorWaveform(
    const StrokePoint *points,
    uint16_t pointCount,
    DrawingTool tool,
    SpanMode span,
    int16_t waveform[kDrawSampleCount]) {
    if ((points == 0) || (pointCount == 0U) || (waveform == 0)) {
        return false;
    }

    const bool freeFit = (tool == DRAW_TOOL_FREE) && (span == SPAN_MODE_FIT);
    int16_t fitted[kDrawSampleCount];
    int16_t *mapped = freeFit ? fitted : waveform;

    static const uint16_t kMaximumStepVertices = 128U;
    StrokePoint stepVertices[kMaximumStepVertices];
    const StrokePoint *renderPoints = points;
    uint16_t renderPointCount = pointCount;
    if (tool == DRAW_TOOL_STEP) {
        renderPointCount = simplifyStepStroke(
            points, pointCount, stepVertices, kMaximumStepVertices);
        renderPoints = stepVertices;
        if (renderPointCount == 0U) {
            return false;
        }
    }

    int16_t sampled[kDrawSampleCount];
    bool valid[kDrawSampleCount];
    memset(sampled, 0, sizeof(sampled));
    memset(valid, 0, sizeof(valid));

    uint16_t minimum = kDrawSampleCount - 1U;
    uint16_t maximum = 0U;
    for (uint16_t point = 0U; point < renderPointCount; ++point) {
        uint16_t index = renderPoints[point].index;
        if (index >= kDrawSampleCount) {
            index = kDrawSampleCount - 1U;
        }

        if (point == 0U) {
            sampled[index] = renderPoints[point].amplitude;
            valid[index] = true;
            minimum = index;
            maximum = index;
            continue;
        }

        uint16_t previousIndex = renderPoints[point - 1U].index;
        if (previousIndex >= kDrawSampleCount) {
            previousIndex = kDrawSampleCount - 1U;
        }
        const int32_t deltaIndex =
            static_cast<int32_t>(index) - previousIndex;
        const int32_t steps = (deltaIndex < 0) ? -deltaIndex : deltaIndex;
        const int32_t direction = (deltaIndex < 0) ? -1 : 1;
        const int32_t previousAmplitude =
            renderPoints[point - 1U].amplitude;
        const int32_t amplitudeDelta =
            static_cast<int32_t>(renderPoints[point].amplitude) -
            previousAmplitude;

        if (steps == 0) {
            sampled[index] = renderPoints[point].amplitude;
            valid[index] = true;
        } else {
            for (int32_t step = 0; step <= steps; ++step) {
                const uint16_t writeIndex = static_cast<uint16_t>(
                    static_cast<int32_t>(previousIndex) +
                    (direction * step));
                int32_t value = previousAmplitude;
                if (tool == DRAW_TOOL_FREE) {
                    value += (amplitudeDelta * step) / steps;
                } else if (step == steps) {
                    value = renderPoints[point].amplitude;
                }
                sampled[writeIndex] = clampToInt16(value);
                valid[writeIndex] = true;
                if (writeIndex < minimum) {
                    minimum = writeIndex;
                }
                if (writeIndex > maximum) {
                    maximum = writeIndex;
                }
            }
        }
        if (index < minimum) {
            minimum = index;
        }
        if (index > maximum) {
            maximum = index;
        }
    }

    if (span == SPAN_MODE_ABS) {
        for (uint16_t i = 0U; i < kDrawSampleCount; ++i) {
            mapped[i] = valid[i] ? sampled[i] : 0;
        }
    } else if (minimum == maximum) {
        for (uint16_t i = 0U; i < kDrawSampleCount; ++i) {
            mapped[i] = sampled[minimum];
        }
    } else {
        const uint32_t sourceSpan = maximum - minimum;
        for (uint16_t i = 0U; i < kDrawSampleCount; ++i) {
            const uint32_t positionQ16 =
                (static_cast<uint32_t>(minimum) << 16) +
                ((static_cast<uint64_t>(i) * sourceSpan << 16) /
                 (kDrawSampleCount - 1U));
            uint16_t left = static_cast<uint16_t>(positionQ16 >> 16);
            if (left > maximum) {
                left = maximum;
            }
            if ((tool == DRAW_TOOL_STEP) || (left == maximum)) {
                mapped[i] = sampled[left];
            } else {
                const uint16_t right = static_cast<uint16_t>(left + 1U);
                const uint16_t fraction =
                    static_cast<uint16_t>(positionQ16 & 0xFFFFU);
                const int32_t value = sampled[left] +
                    static_cast<int32_t>(
                        (static_cast<int64_t>(sampled[right] - sampled[left]) *
                         fraction) >> 16);
                mapped[i] = clampToInt16(value);
            }
        }
    }

    if (tool == DRAW_TOOL_FREE) {
        smoothFreehand(mapped);
    }
    if (freeFit) {
        // The plotted zero lies between pixel rows. Accept an endpoint within
        // roughly one pixel and keep smoothing from moving it off that line.
        static const int32_t kEndpointZeroTolerance = 512;
        if (absolute32(sampled[minimum]) <= kEndpointZeroTolerance) {
            mapped[0] = 0;
        }
        if (absolute32(sampled[maximum]) <= kEndpointZeroTolerance) {
            mapped[kDrawSampleCount - 1U] = 0;
        }
        return fitFreehandCycle(mapped, waveform);
    }
    return true;
}

/*
 * Resamples FREE with linear interpolation and STEP with held levels.
 * DC removal and normalization are repeated after FREE boundary processing
 * to account for the modified samples.
 */
void conditionWaveform(
    const int16_t waveform[kDrawSampleCount],
    int16_t table[kPlTableSampleCount],
    bool preserveHardEdges) {

    int16_t smoothed[kDrawSampleCount];
    for (uint16_t i = 0; i < kDrawSampleCount; ++i) {
        const uint16_t im1 = static_cast<uint16_t>((i + 255U) & 0x00FFU);
        const uint16_t ip1 = static_cast<uint16_t>((i + 1U) & 0x00FFU);
        smoothed[i] = preserveHardEdges ? waveform[i] :
            medianOfThree(waveform[im1], waveform[i], waveform[ip1]);
    }

    for (uint16_t n = 0; n < kPlTableSampleCount; ++n) {
        const uint32_t positionQ16 = static_cast<uint32_t>(
            (static_cast<uint64_t>(n) * kDrawSampleCount * 65536U) /
            kPlTableSampleCount);
        const uint16_t index = static_cast<uint16_t>(positionQ16 >> 16);
        const uint16_t next = static_cast<uint16_t>((index + 1U) & 0x00FFU);
        const uint16_t fraction = static_cast<uint16_t>(positionQ16 & 0xFFFFU);
        const int32_t a = smoothed[index];
        if (preserveHardEdges) {

            table[n] = static_cast<int16_t>(a);
        } else {
            const int32_t delta = static_cast<int32_t>(smoothed[next]) - a;
            table[n] = clampToInt16(
                a + static_cast<int32_t>(
                    (static_cast<int64_t>(delta) * fraction) >> 16));
        }
    }

    removeDc(table);
    normalize(table);

    if (!preserveHardEdges) {
        bridgeLargeLoopDiscontinuity(table);
    }
    removeDc(table);
    normalize(table);
}

/*
 * Applies DC and boundary processing with attenuation-only peak limiting.
 */
void sanitizeImportedFrame(int16_t table[kPlTableSampleCount]) {
    if (table == 0) {
        return;
    }

    removeDc(table);
    limitPeak(table);
    bridgeLargeLoopDiscontinuity(table);
    removeDc(table);
    limitPeak(table);
}

/*
 * Finds a coarse circular correlation using eight-sample block sums,
 * then compares nearby shifts at full resolution. A temporary buffer
 * holds the rotated candidate during the final copy.
 */
uint16_t alignFramePhase(
    const int16_t reference[kPlTableSampleCount],
    int16_t candidate[kPlTableSampleCount]) {
    if ((reference == 0) || (candidate == 0)) {
        return 0U;
    }

    int32_t referenceCoarse[kDrawSampleCount];
    int32_t candidateCoarse[kDrawSampleCount];
    for (uint16_t block = 0U; block < kDrawSampleCount; ++block) {
        int32_t referenceSum = 0;
        int32_t candidateSum = 0;
        const uint16_t base = static_cast<uint16_t>(block * 8U);
        for (uint16_t tap = 0U; tap < 8U; ++tap) {
            referenceSum += reference[base + tap];
            candidateSum += candidate[base + tap];
        }
        referenceCoarse[block] = referenceSum;
        candidateCoarse[block] = candidateSum;
    }

    int64_t bestCorrelation = (-9223372036854775807LL - 1LL);
    uint16_t bestCoarseShift = 0U;
    for (uint16_t shift = 0U; shift < kDrawSampleCount; ++shift) {
        int64_t correlation = 0;
        for (uint16_t i = 0U; i < kDrawSampleCount; ++i) {
            const uint16_t candidateBlock = static_cast<uint16_t>(
                (i + shift) & 0x00FFU);
            correlation += static_cast<int64_t>(referenceCoarse[i]) *
                           candidateCoarse[candidateBlock];
        }
        if (correlation > bestCorrelation) {
            bestCorrelation = correlation;
            bestCoarseShift = shift;
        }
    }

    uint16_t bestShift = static_cast<uint16_t>(bestCoarseShift * 8U);
    bestCorrelation = (-9223372036854775807LL - 1LL);
    for (int16_t adjustment = -8; adjustment <= 8; ++adjustment) {
        int32_t shift = static_cast<int32_t>(bestCoarseShift) * 8 + adjustment;
        while (shift < 0) {
            shift += kPlTableSampleCount;
        }
        while (shift >= kPlTableSampleCount) {
            shift -= kPlTableSampleCount;
        }

        int64_t correlation = 0;
        for (uint16_t i = 0U; i < kPlTableSampleCount; ++i) {
            const uint16_t candidateIndex = static_cast<uint16_t>(
                (static_cast<uint32_t>(i) + shift) & 0x07FFU);
            correlation += static_cast<int32_t>(reference[i]) *
                           candidate[candidateIndex];
        }
        if (correlation > bestCorrelation) {
            bestCorrelation = correlation;
            bestShift = static_cast<uint16_t>(shift);
        }
    }

    if (bestShift != 0U) {
        static int16_t rotated[kPlTableSampleCount];
        for (uint16_t i = 0U; i < kPlTableSampleCount; ++i) {
            rotated[i] = candidate[static_cast<uint16_t>(
                (static_cast<uint32_t>(i) + bestShift) & 0x07FFU)];
        }
        memcpy(candidate, rotated, sizeof(rotated));
    }
    return bestShift;
}

/*
 * Processes frames in order, aligning each to its already-aligned predecessor.
 */
void alignWavetablePhases(WavetableData *wavetable) {
    if ((wavetable == 0) || (wavetable->frameCount < 2U)) {
        return;
    }
    uint16_t count = wavetable->frameCount;
    if (count > kMaxWavetableFrames) {
        count = kMaxWavetableFrames;
    }
    for (uint16_t frame = 1U; frame < count; ++frame) {
        alignFramePhase(
            wavetable->frames[frame - 1U], wavetable->frames[frame]);
    }
}

/*
 * Selects adjacent frames from the full frame count and blends them
 * using widened integer arithmetic. Endpoint positions select the exact
 * first and last frames.
 */
void morphWavetable(
    const WavetableData &wavetable,
    uint16_t position,
    int16_t table[kPlTableSampleCount]) {
    if (table == 0) {
        return;
    }
    if (wavetable.frameCount == 0U) {
        for (uint16_t i = 0U; i < kPlTableSampleCount; ++i) {
            table[i] = 0;
        }
        return;
    }

    uint16_t frameCount = wavetable.frameCount;
    if (frameCount > kMaxWavetableFrames) {
        frameCount = kMaxWavetableFrames;
    }
    if ((frameCount == 1U) || (position == 0U)) {
        for (uint16_t i = 0U; i < kPlTableSampleCount; ++i) {
            table[i] = wavetable.frames[0][i];
        }
        return;
    }
    if (position == kMorphPositionMax) {
        for (uint16_t i = 0U; i < kPlTableSampleCount; ++i) {
            table[i] = wavetable.frames[frameCount - 1U][i];
        }
        return;
    }

    const uint64_t scaled =
        static_cast<uint64_t>(position) * (frameCount - 1U) * 65536U /
        kMorphPositionMax;
    uint16_t leftFrame = static_cast<uint16_t>(scaled >> 16);
    if (leftFrame >= (frameCount - 1U)) {
        leftFrame = static_cast<uint16_t>(frameCount - 2U);
    }
    const uint16_t rightFrame = static_cast<uint16_t>(leftFrame + 1U);
    const uint16_t fraction = static_cast<uint16_t>(scaled & 0xFFFFU);

    for (uint16_t i = 0U; i < kPlTableSampleCount; ++i) {
        const int32_t left = wavetable.frames[leftFrame][i];
        const int32_t delta =
            static_cast<int32_t>(wavetable.frames[rightFrame][i]) - left;
        const int64_t product = static_cast<int64_t>(delta) * fraction;
        const int32_t contribution = static_cast<int32_t>(
            (product >= 0) ? ((product + 32768) / 65536)
                           : ((product - 32768) / 65536));
        const int32_t blended = left + contribution;
        table[i] = clampToInt16(blended);
    }
}

/*
 * Selects evenly spaced full-resolution samples for the editor array.
 */
void downsampleTableForEditor(
    const int16_t table[kPlTableSampleCount],
    int16_t waveform[kDrawSampleCount]) {
    if ((table == 0) || (waveform == 0)) {
        return;
    }

    for (uint16_t i = 0U; i < kDrawSampleCount; ++i) {
        const uint16_t source = static_cast<uint16_t>(
            (static_cast<uint32_t>(i) * kPlTableSampleCount) /
            kDrawSampleCount);
        waveform[i] = table[source];
    }
}

/*
 * Uses widened differences and explicit endpoint cases to blend
 * the displayed A/B traces.
 */
void blendEditorWaveforms(
    const int16_t left[kDrawSampleCount],
    const int16_t right[kDrawSampleCount],
    uint16_t position,
    int16_t output[kDrawSampleCount]) {
    if ((left == 0) || (right == 0) || (output == 0)) {
        return;
    }
    if (position == 0U) {
        memcpy(output, left, kDrawSampleCount * sizeof(int16_t));
        return;
    }
    if (position == kMorphPositionMax) {
        memcpy(output, right, kDrawSampleCount * sizeof(int16_t));
        return;
    }

    for (uint16_t i = 0U; i < kDrawSampleCount; ++i) {
        const int32_t a = left[i];
        const int32_t delta = static_cast<int32_t>(right[i]) - a;
        output[i] = clampToInt16(a + static_cast<int32_t>(
            (static_cast<int64_t>(delta) * position) >> 16));
    }
}

/*
 * Measures every adjacent step, including the cycle boundary.
 */
uint16_t maximumAdjacentDifference(const int16_t *samples, uint16_t count) {
    if ((samples == 0) || (count < 2U)) {
        return 0U;
    }

    int32_t maximum = 0;
    for (uint16_t i = 0U; i < count; ++i) {
        const uint16_t next = static_cast<uint16_t>((i + 1U) % count);
        const int32_t step = absolute32(
            static_cast<int32_t>(samples[next]) - samples[i]);
        if (step > maximum) {
            maximum = step;
        }
    }
    return static_cast<uint16_t>(maximum);
}

/*
 * Uses a 64-bit accumulator for the sum, then divides by the sample count.
 */
int32_t waveformMean(const int16_t *samples, uint16_t count) {
    if ((samples == 0) || (count == 0U)) {
        return 0;
    }

    int64_t sum = 0;
    for (uint16_t i = 0; i < count; ++i) {
        sum += samples[i];
    }
    return static_cast<int32_t>(sum / count);
}

/*
 * Widens the first and last values before calculating their difference.
 */
uint16_t endpointDifference(const int16_t *samples, uint16_t count) {
    if ((samples == 0) || (count < 2U)) {
        return 0U;
    }

    int32_t difference =
        static_cast<int32_t>(samples[0]) - samples[count - 1U];
    if (difference < 0) {
        difference = -difference;
    }
    return static_cast<uint16_t>(difference);
}

}

/*
 * Defines the position follower used while drawing FREE waveforms.
 * A small inner radius rejects jitter. Following slows inside the outer radius
 * and catches up during larger moves. Positions use calibrated screen pixels.
 * The radial-follow approach is adapted from AbstractQbit's OpenTabletDriver
 * plugin for the SynthSlate drawing path.
 *
 * Reference: https://github.com/AbstractQbit/AbstractOTDPlugins/tree/master/RadialFollow
 */

#ifndef SYNTHSLATE_SYNTH_RADIAL_FOLLOW_H
#define SYNTHSLATE_SYNTH_RADIAL_FOLLOW_H

#include <stdint.h>

namespace synthslate {

struct RadialFollowPoint {
    float x;
    float y;
};

struct RadialFollowSettings {
    float innerRadiusPixels;
    float outerRadiusPixels;
    float responseMs;
    float kneePixels;
    uint32_t resetGapUs;
};

class RadialFollow {
public:
    /*
     * Uses the FREE drawing settings from synth_board_config.h.
     * The first input starts at its supplied position.
     */
    RadialFollow();

    /*
     * Uses explicit settings. Negative or nonfinite values become zero.
     * The outer radius is raised to the inner radius when needed, and the knee
     * width is limited to the distance between them.
     */
    explicit RadialFollow(const RadialFollowSettings &settings);

    /*
     * Ends the previous stroke so the next input starts at the new contact.
     */
    void reset();

    /*
     * Follows the supplied position using elapsed microseconds between calls.
     * Motion inside the inner radius is held. The response time controls the
     * approach, while the outer radius limits the remaining distance. A soft
     * knee blends into that limit. A long gap starts at the current input.
     * Invalid coordinates retain the last output. Unsigned subtraction keeps
     * elapsed time valid when the microsecond counter wraps.
     */
    RadialFollowPoint filter(float x, float y, uint32_t nowUs);

    /*
     * Returns the last accepted input as the stroke endpoint and resets the
     * follower. The GUI records this point before processing the completed cycle.
     */
    RadialFollowPoint finish();

private:
    RadialFollowSettings settings_;
    RadialFollowPoint position_;
    RadialFollowPoint target_;
    uint32_t lastUs_;
    bool initialized_;
};

}

#endif

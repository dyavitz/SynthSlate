/*
 * Follows the stylus with a radius-limited, time-based position filter.
 * This C++ adaptation of the radial-follow approach uses elapsed time for its
 * response and a quadratic soft knee near the outer limit. Fractional positions
 * retain small movements between display pixels. It runs on the processing
 * system for each FREE drawing sample. See the header for the original reference.
 */

#include "synth_radial_follow.h"

#include <cmath>

#include "synth_board_config.h"

namespace synthslate {
namespace {

/*
 * Bounds an editable distance or time setting to a finite, nonnegative value.
 */
float nonnegative(float value) {
    return std::isfinite(value) && value > 0.0f ? value : 0.0f;
}

}

RadialFollow::RadialFollow()
    : RadialFollow(RadialFollowSettings{
          SYNTH_FREE_RADIAL_INNER_RADIUS_PX,
          SYNTH_FREE_RADIAL_OUTER_RADIUS_PX,
          SYNTH_FREE_RADIAL_RESPONSE_MS,
          SYNTH_FREE_RADIAL_KNEE_PX,
          SYNTH_FREE_RADIAL_RESET_GAP_US}) {
}

RadialFollow::RadialFollow(const RadialFollowSettings &settings)
    : settings_(settings), position_{0.0f, 0.0f}, target_{0.0f, 0.0f},
      lastUs_(0U), initialized_(false) {
    settings_.innerRadiusPixels = nonnegative(settings_.innerRadiusPixels);
    settings_.outerRadiusPixels = nonnegative(settings_.outerRadiusPixels);
    if (settings_.outerRadiusPixels < settings_.innerRadiusPixels) {
        settings_.outerRadiusPixels = settings_.innerRadiusPixels;
    }
    settings_.responseMs = nonnegative(settings_.responseMs);
    settings_.kneePixels = nonnegative(settings_.kneePixels);
    const float width = settings_.outerRadiusPixels - settings_.innerRadiusPixels;
    if (settings_.kneePixels > width) {
        settings_.kneePixels = width;
    }
}

void RadialFollow::reset() {
    initialized_ = false;
}

RadialFollowPoint RadialFollow::filter(float x, float y, uint32_t nowUs) {
    if (!std::isfinite(x) || !std::isfinite(y)) {
        return position_;
    }
    target_ = {x, y};
    const uint32_t elapsedUs = nowUs - lastUs_;
    lastUs_ = nowUs;
    if (!initialized_ || (settings_.resetGapUs != 0U &&
                         elapsedUs >= settings_.resetGapUs)) {
        initialized_ = true;
        position_ = target_;
        return position_;
    }

    const float dx = x - position_.x;
    const float dy = y - position_.y;
    const float distance = std::sqrt(dx * dx + dy * dy);
    const float inner = settings_.innerRadiusPixels;
    if (distance <= inner || distance == 0.0f) {
        return position_;
    }

    const float elapsedMs = static_cast<float>(elapsedUs) * 0.001f;
    const float response = settings_.responseMs;
    // Elapsed time keeps the response consistent when display work changes the poll interval.
    const float gain = response == 0.0f ? 1.0f :
        elapsedMs / (response + elapsedMs);
    float remaining = distance - (distance - inner) * gain;
    const float outer = settings_.outerRadiusPixels;
    const float knee = settings_.kneePixels;
    if (knee > 0.0f && remaining > outer - knee) {
        if (remaining >= outer + knee) {
            remaining = outer;
        } else {
            // This joins the normal follow distance to the outer limit smoothly.
            const float intoKnee = remaining - (outer - knee);
            remaining -= (intoKnee * intoKnee) / (4.0f * knee);
        }
    } else if (remaining > outer) {
        remaining = outer;
    }

    const float fraction = (distance - remaining) / distance;
    position_.x += dx * fraction;
    position_.y += dy * fraction;
    return position_;
}

RadialFollowPoint RadialFollow::finish() {
    position_ = target_;
    reset();
    return position_;
}

}

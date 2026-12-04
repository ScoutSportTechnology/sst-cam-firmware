#include "domain/vision/services/director.hpp"

#include <algorithm>
#include <cmath>

namespace sst::vision {
namespace {
constexpr float kPanoramaWidth = 7500;
constexpr float kPanoramaHeight = 2160;
constexpr float kNsPerSecond = 1'000'000'000.0F;
constexpr std::uint64_t kLookAheadNs = 1'500'000'000;
constexpr std::uint64_t kStaleNs = 500'000'000;
constexpr float kMaxPanPerSecond = 3000;
constexpr float kMaxZoomPerSecond = 1500;
constexpr float kMinCropWidth = 2400;
constexpr float kMaxCropWidth = 3840;
constexpr float kHalf = 0.5F;
constexpr float kMinimumBallConfidence = 0.5F;

// Limit per-frame movement; a missing observation returns toward a safe wide center.
auto MoveTowards(float from, float target, float max_delta) -> float {
    return from + std::clamp(target - from, -max_delta, max_delta);
}
}  // namespace

auto Director::Pose(const TrackSet& tracks,
                    std::uint64_t output_timestamp_ns) -> VirtualCameraPose {
    float target_x = kPanoramaWidth * kHalf;
    float target_y = kPanoramaHeight * kHalf;
    float target_width = kMaxCropWidth;
    const bool has_observation = tracks.ball.has_value() || !tracks.persons.empty();
    const bool valid_time = has_observation &&
                            tracks.sensor_timestamp_ns <= output_timestamp_ns + kLookAheadNs &&
                            tracks.sensor_timestamp_ns + kStaleNs >= output_timestamp_ns;
    if (valid_time && tracks.ball && tracks.ball->confidence >= kMinimumBallConfidence) {
        const float lookahead = std::min(
            static_cast<float>(output_timestamp_ns + kLookAheadNs - tracks.sensor_timestamp_ns) /
                kNsPerSecond,
            1.5F);
        target_x = tracks.ball->box.x + tracks.ball->box.w * kHalf + tracks.ball->vx * lookahead;
        target_y = tracks.ball->box.y + tracks.ball->box.h * kHalf + tracks.ball->vy * lookahead;
        target_width = kMinCropWidth;
    } else if (valid_time && !tracks.persons.empty()) {
        float sum_x = 0;
        float sum_y = 0;
        for (const auto& person : tracks.persons) {
            sum_x += person.box.x + person.box.w * kHalf;
            sum_y += person.box.y + person.box.h * kHalf;
        }
        target_x = sum_x / static_cast<float>(tracks.persons.size());
        target_y = sum_y / static_cast<float>(tracks.persons.size());
    }
    const float seconds =
        !has_previous_output_ || output_timestamp_ns <= previous_output_ns_
            ? 0.0F
            : std::min(static_cast<float>(output_timestamp_ns - previous_output_ns_) / kNsPerSecond,
                       0.1F);
    if (has_previous_output_) {
        pose_.crop_width = MoveTowards(pose_.crop_width, target_width, kMaxZoomPerSecond * seconds);
        const float half_width = pose_.crop_width * kHalf;
        pose_.center_x =
            std::clamp(MoveTowards(pose_.center_x, target_x, kMaxPanPerSecond * seconds),
                       half_width, kPanoramaWidth - half_width);
        const float half_height = pose_.crop_width * 1080.0F / 1920.0F * kHalf;
        pose_.center_y =
            std::clamp(MoveTowards(pose_.center_y, target_y, kMaxPanPerSecond * seconds),
                       half_height, kPanoramaHeight - half_height);
    }
    previous_output_ns_ = output_timestamp_ns;
    has_previous_output_ = true;
    return pose_;
}

}  // namespace sst::vision

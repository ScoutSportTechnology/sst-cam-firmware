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

float MoveTowards(float from, float target, float max_delta) {
    return from + std::clamp(target - from, -max_delta, max_delta);
}
}  // namespace

VirtualCameraPose Director::Pose(const TrackSet& tracks, std::uint64_t output_timestamp_ns) {
    float target_x = kPanoramaWidth * 0.5F;
    float target_y = kPanoramaHeight * 0.5F;
    float target_width = kMaxCropWidth;
    const bool valid_time = tracks.sensor_timestamp_ns != 0 &&
                            tracks.sensor_timestamp_ns <= output_timestamp_ns + kLookAheadNs &&
                            tracks.sensor_timestamp_ns + kStaleNs >= output_timestamp_ns;
    if (valid_time && tracks.ball && tracks.ball->confidence >= 0.5F) {
        const float lookahead = std::min(
            static_cast<float>(output_timestamp_ns + kLookAheadNs - tracks.sensor_timestamp_ns) /
                kNsPerSecond,
            1.5F);
        target_x = tracks.ball->box.x + tracks.ball->box.w * 0.5F +
                   tracks.ball->vx * lookahead;
        target_y = tracks.ball->box.y + tracks.ball->box.h * 0.5F +
                   tracks.ball->vy * lookahead;
        target_width = kMinCropWidth;
    } else if (valid_time && !tracks.persons.empty()) {
        float sum_x = 0;
        float sum_y = 0;
        for (const auto& person : tracks.persons) {
            sum_x += person.box.x + person.box.w * 0.5F;
            sum_y += person.box.y + person.box.h * 0.5F;
        }
        target_x = sum_x / static_cast<float>(tracks.persons.size());
        target_y = sum_y / static_cast<float>(tracks.persons.size());
    }
    const float seconds = previous_output_ns_ == 0 || output_timestamp_ns <= previous_output_ns_
                              ? 0.0F
                              : std::min(static_cast<float>(output_timestamp_ns - previous_output_ns_) /
                                             kNsPerSecond,
                                         0.1F);
    if (previous_output_ns_ != 0) {
        pose_.crop_width = MoveTowards(pose_.crop_width, target_width,
                                       kMaxZoomPerSecond * seconds);
        const float half_width = pose_.crop_width * 0.5F;
        pose_.center_x = std::clamp(
            MoveTowards(pose_.center_x, target_x, kMaxPanPerSecond * seconds), half_width,
            kPanoramaWidth - half_width);
        const float half_height = pose_.crop_width * 1080.0F / 1920.0F * 0.5F;
        pose_.center_y = std::clamp(
            MoveTowards(pose_.center_y, target_y, kMaxPanPerSecond * seconds), half_height,
            kPanoramaHeight - half_height);
    }
    previous_output_ns_ = output_timestamp_ns;
    return pose_;
}

}  // namespace sst::vision

#include "domain/vision/services/director.hpp"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <utility>
#include <vector>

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
constexpr std::uint64_t kBallPersistenceNs = 66'000'000;
constexpr float kMinimumBallSpeed = 250;
constexpr float kMinimumPlayerSpeed = 150;
constexpr float kNearbyPlayerDistance = 700;
constexpr float kPlayerVerticalWeight = 0.8F;

// Limit per-frame movement; a missing observation returns toward a safe wide center.
auto MoveTowards(float from, float target, float max_delta) -> float {
    return from + std::clamp(target - from, -max_delta, max_delta);
}

// Ignore isolated figures when a denser group identifies the action.
auto PlayerClusterCenter(const std::vector<Track>& persons) -> std::pair<float, float> {
    const Track* anchor = &persons.front();
    std::size_t best_count = 0;
    for (const auto& candidate : persons) {
        const float candidate_x = candidate.box.x + candidate.box.w * kHalf;
        const float candidate_y = candidate.box.y + candidate.box.h * kHalf;
        const auto count = std::ranges::count_if(persons, [&](const Track& person) {
            return std::hypot(person.box.x + person.box.w * kHalf - candidate_x,
                              person.box.y + person.box.h * kHalf - candidate_y) <=
                   kNearbyPlayerDistance;
        });
        if (static_cast<std::size_t>(count) > best_count) {
            best_count = static_cast<std::size_t>(count);
            anchor = &candidate;
        }
    }
    const float anchor_x = anchor->box.x + anchor->box.w * kHalf;
    const float anchor_y = anchor->box.y + anchor->box.h * kHalf;
    float sum_x = 0;
    float sum_y = 0;
    for (const auto& person : persons) {
        const float person_x = person.box.x + person.box.w * kHalf;
        const float person_y = person.box.y + person.box.h * kHalf;
        if (std::hypot(person_x - anchor_x, person_y - anchor_y) <= kNearbyPlayerDistance) {
            sum_x += person_x;
            sum_y += person_y;
        }
    }
    return {sum_x / static_cast<float>(best_count), sum_y / static_cast<float>(best_count)};
}

auto BallIsRelevant(const Track& ball, const std::vector<Track>& persons) -> bool {
    if (std::hypot(ball.vx, ball.vy) >= kMinimumBallSpeed) {
        return true;
    }
    const float ball_x = ball.box.x + ball.box.w * kHalf;
    const float ball_y = ball.box.y + ball.box.h * kHalf;
    return std::ranges::any_of(persons, [&](const Track& person) {
        return std::hypot(person.vx, person.vy) >= kMinimumPlayerSpeed &&
               std::hypot(person.box.x + person.box.w * kHalf - ball_x,
                          person.box.y + person.box.h * kHalf - ball_y) <= kNearbyPlayerDistance;
    });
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
    const bool ball_candidate =
        valid_time && tracks.ball && tracks.ball->confidence >= kMinimumBallConfidence;
    if (!ball_candidate ||
        (has_ball_ &&
         (tracks.ball->id != ball_id_ || tracks.sensor_timestamp_ns < ball_last_seen_ns_ ||
          tracks.sensor_timestamp_ns - ball_last_seen_ns_ > kStaleNs))) {
        has_ball_ = false;
    }
    if (ball_candidate && !has_ball_) {
        ball_id_ = tracks.ball->id;
        ball_first_seen_ns_ = tracks.sensor_timestamp_ns;
        has_ball_ = true;
    }
    if (ball_candidate) {
        ball_last_seen_ns_ = tracks.sensor_timestamp_ns;
    }
    const auto player_center = valid_time && !tracks.persons.empty()
                                   ? PlayerClusterCenter(tracks.persons)
                                   : std::pair{kPanoramaWidth * kHalf, kPanoramaHeight * kHalf};
    target_x = player_center.first;
    target_y = player_center.second;
    if (ball_candidate && tracks.sensor_timestamp_ns - ball_first_seen_ns_ >= kBallPersistenceNs) {
        const auto& ball = *tracks.ball;
        const float ball_x = ball.box.x + ball.box.w * kHalf;
        const float ball_y = ball.box.y + ball.box.h * kHalf;
        if (BallIsRelevant(ball, tracks.persons)) {
            const float lookahead = std::min(static_cast<float>(output_timestamp_ns + kLookAheadNs -
                                                                tracks.sensor_timestamp_ns) /
                                                 kNsPerSecond,
                                             1.5F);
            target_x = ball_x + ball.vx * lookahead;
            target_y = ball_y + ball.vy * lookahead;
            if (!tracks.persons.empty()) {
                target_y += kPlayerVerticalWeight * (player_center.second - target_y);
            }
            target_width = kMinCropWidth;
        }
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

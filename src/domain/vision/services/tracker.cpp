#include "domain/vision/services/tracker.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <ranges>

#include "domain/vision/services/dedupe.hpp"

namespace sst::vision {
namespace {
constexpr float kNsPerSecond = 1'000'000'000.0F;
constexpr std::uint64_t kTrackLifetimeNs = 500'000'000;
constexpr float kHighConfidence = 0.6F;
constexpr float kLowConfidence = 0.2F;
constexpr float kMaxPersonDistance = 140.0F;
constexpr float kMaxBallDistance = 220.0F;
constexpr float kHalf = 0.5F;

auto CenterX(const DetectionBox& box) -> float { return box.x + box.w * kHalf; }
auto CenterY(const DetectionBox& box) -> float { return box.y + box.h * kHalf; }

auto Distance(const Track& track, const DetectionBox& box, float elapsed) -> float {
    const float delta_x = CenterX(track.box) + track.vx * elapsed - CenterX(box);
    const float delta_y = CenterY(track.box) + track.vy * elapsed - CenterY(box);
    return std::hypot(delta_x, delta_y);
}
}  // namespace

auto Tracker::Update(const DetectionSet& detections) -> TrackSet {
    if (detections.sensor_timestamp_ns <= current_.sensor_timestamp_ns &&
        current_.sensor_timestamp_ns != 0) {
        return current_;
    }
    std::vector<ProjectedDetection> projected;
    projected.reserve(detections.detections.size());
    for (const auto& detection : detections.detections) {
        if (auto mapped = geometry_.ToPanorama(detection)) {
            projected.push_back(*mapped);
        }
    }
    projected = Dedupe(std::move(projected));
    const auto elapsed_ns = detections.sensor_timestamp_ns - current_.sensor_timestamp_ns;
    UpdateClass(
        persons_, projected,
        {DetectionClass::kPerson, kMaxPersonDistance, detections.sensor_timestamp_ns, elapsed_ns});
    UpdateClass(
        balls_, projected,
        {DetectionClass::kBall, kMaxBallDistance, detections.sensor_timestamp_ns, elapsed_ns});
    current_ = {detections.pair_id, detections.sensor_timestamp_ns, {}, std::nullopt};
    for (const auto& state : persons_) {
        current_.persons.push_back(state.track);
    }
    if (!balls_.empty()) {
        const auto best = std::ranges::max_element(
            balls_, {}, [](const State& state) { return state.track.confidence; });
        current_.ball = best->track;
    }
    return current_;
}

auto Tracker::UpdateClass(std::vector<State>& states,
                          const std::vector<ProjectedDetection>& projected,
                          AssociationContext context) -> void {
    const float elapsed = static_cast<float>(context.elapsed_ns) / kNsPerSecond;
    for (auto& state : states) {
        state.age_ns += context.elapsed_ns;
        state.track.box.x += state.track.vx * elapsed;
        state.track.box.y += state.track.vy * elapsed;
    }
    std::vector<bool> matched(states.size(), false);
    const auto nearest = [&](const DetectionBox& box) {
        std::size_t best = states.size();
        float distance = context.max_distance;
        for (std::size_t index = 0; index < states.size(); ++index) {
            if (matched[index]) {
                continue;
            }
            const float candidate = Distance(states[index].track, box, 0);
            if (candidate < distance) {
                distance = candidate;
                best = index;
            }
        }
        return best;
    };
    for (float threshold : {kHighConfidence, kLowConfidence}) {
        for (const auto& detection : projected) {
            if (detection.kind != context.kind || detection.confidence < threshold ||
                (threshold == kLowConfidence && detection.confidence >= kHighConfidence)) {
                continue;
            }
            const auto best = nearest(detection.box);
            if (best != states.size()) {
                auto& state = states[best];
                const float observed_seconds =
                    static_cast<float>(context.timestamp_ns - state.observed_ns) / kNsPerSecond;
                if (observed_seconds > 0) {
                    state.track.vx = (CenterX(detection.box) - CenterX(state.track.box) +
                                      state.track.vx * elapsed) /
                                     observed_seconds;
                    state.track.vy = (CenterY(detection.box) - CenterY(state.track.box) +
                                      state.track.vy * elapsed) /
                                     observed_seconds;
                }
                state.track.box = detection.box;
                state.track.confidence = detection.confidence;
                state.observed_ns = context.timestamp_ns;
                state.age_ns = 0;
                matched[best] = true;
            } else if (threshold == kHighConfidence) {
                states.push_back(
                    {{next_id_++, context.kind, detection.box, 0, 0, detection.confidence},
                     context.timestamp_ns,
                     0});
                matched.push_back(true);
            }
        }
    }
    std::erase_if(states, [](const State& state) { return state.age_ns > kTrackLifetimeNs; });
}

}  // namespace sst::vision

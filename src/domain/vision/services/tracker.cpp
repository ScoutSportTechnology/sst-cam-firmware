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
constexpr float kMaxBallSpeed = 3000.0F;  // pixels/s; reject 1 ms jumps across the field
constexpr float kMotionTieBreak = 0.25F;
constexpr float kBirthDuplicateTolerance = 0.1F;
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
        if (best->observed_ns != detections.sensor_timestamp_ns) {
            current_.ball->confidence = 0;
        }
    }
    return current_;
}

auto Tracker::UpdateClass(std::vector<State>& states,
                          const std::vector<ProjectedDetection>& projected,
                          AssociationContext context) -> void {
    const float elapsed = static_cast<float>(context.elapsed_ns) / kNsPerSecond;
    std::erase_if(states, [&](const State& state) {
        return state.age_ns > kTrackLifetimeNs ||
               context.elapsed_ns > kTrackLifetimeNs - state.age_ns;
    });
    for (auto& state : states) {
        state.age_ns += context.elapsed_ns;
        if (state.velocity_established) {
            state.track.box.x += state.track.vx * elapsed;
            state.track.box.y += state.track.vy * elapsed;
        }
    }
    MatchDetections(states, projected, context);
    std::erase_if(states, [](const State& state) { return state.age_ns > kTrackLifetimeNs; });
}

auto Tracker::MatchDetections(std::vector<State>& states,
                              const std::vector<ProjectedDetection>& projected,
                              AssociationContext context) -> void {
    MatchState match{
        std::vector<bool>(states.size(), false), std::vector<bool>(projected.size(), false), {}};
    for (float threshold : {kHighConfidence, kLowConfidence}) {
        MatchPass(states, projected, context, threshold, match);
    }
}

auto Tracker::BestMatch(const std::vector<State>& states,
                        const std::vector<ProjectedDetection>& projected,
                        AssociationContext context, float threshold,
                        const MatchState& match) -> std::pair<std::size_t, std::size_t> {
    std::size_t best = states.size();
    std::size_t chosen = projected.size();
    float lowest = context.max_distance;
    for (std::size_t index = 0; index < projected.size(); ++index) {
        const auto& detection = projected[index];
        if (match.used[index] || detection.kind != context.kind ||
            detection.confidence < threshold ||
            (threshold == kLowConfidence && detection.confidence >= kHighConfidence)) {
            continue;
        }
        for (std::size_t state_index = 0; state_index < states.size(); ++state_index) {
            if (match.matched[state_index]) {
                continue;
            }
            const auto& state = states[state_index];
            const float candidate = Distance(state.track, detection.box, 0);
            const float seconds =
                static_cast<float>(context.timestamp_ns - state.observed_ns) / kNsPerSecond;
            if (context.kind == DetectionClass::kBall && seconds > 0 &&
                candidate > kMaxBallSpeed * seconds) {
                continue;
            }
            const float direction = state.track.vx;
            const float displacement = CenterX(detection.box) - CenterX(state.observed_box);
            const float alignment =
                direction == 0 ? 0 : displacement * std::copysign(1.0F, direction);
            const float score = candidate - kMotionTieBreak * alignment;
            if (score < lowest) {
                lowest = score;
                best = state_index;
                chosen = index;
            }
        }
    }
    return {best, chosen};
}

auto Tracker::MatchPass(std::vector<State>& states,
                        const std::vector<ProjectedDetection>& projected,
                        AssociationContext context, float threshold, MatchState& match) -> void {
    for (;;) {
        const auto [best, chosen] = BestMatch(states, projected, context, threshold, match);
        if (chosen == projected.size()) {
            break;
        }
        const auto& detection = projected[chosen];
        auto& state = states[best];
        match.used[chosen] = true;
        const float observed_seconds =
            static_cast<float>(context.timestamp_ns - state.observed_ns) / kNsPerSecond;
        if (observed_seconds > 0) {
            state.track.vx =
                (CenterX(detection.box) - CenterX(state.observed_box)) / observed_seconds;
            state.track.vy =
                (CenterY(detection.box) - CenterY(state.observed_box)) / observed_seconds;
        }
        state.velocity_established = true;
        state.observed_box = detection.box;
        state.track.box = detection.box;
        state.track.confidence = detection.confidence;
        state.observed_ns = context.timestamp_ns;
        state.age_ns = 0;
        match.matched[best] = true;
        match.accepted.push_back(detection.box);
    }
    for (std::size_t index = 0; index < projected.size(); ++index) {
        const auto& detection = projected[index];
        if (match.used[index] || detection.kind != context.kind ||
            detection.confidence < threshold ||
            (threshold == kLowConfidence && detection.confidence >= kHighConfidence)) {
            continue;
        }
        if (threshold == kHighConfidence &&
            std::ranges::none_of(match.accepted, [&](const DetectionBox& box) {
                const float horizontal = std::abs(CenterX(box) - CenterX(detection.box));
                const float vertical = std::abs(CenterY(box) - CenterY(detection.box));
                return horizontal < std::min(box.w, detection.box.w) * kBirthDuplicateTolerance &&
                       vertical < std::min(box.h, detection.box.h) * kBirthDuplicateTolerance;
            })) {
            states.push_back({{next_id_++, context.kind, detection.box, 0, 0, detection.confidence},
                              detection.box,
                              context.timestamp_ns,
                              0});
            match.matched.push_back(true);
            match.accepted.push_back(detection.box);
        }
        match.used[index] = true;
    }
}

}  // namespace sst::vision

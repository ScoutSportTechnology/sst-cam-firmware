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

float CenterX(const DetectionBox& box) { return box.x + box.w * 0.5F; }
float CenterY(const DetectionBox& box) { return box.y + box.h * 0.5F; }

float Distance(const Track& track, const DetectionBox& box, float elapsed) {
    const float dx = CenterX(track.box) + track.vx * elapsed - CenterX(box);
    const float dy = CenterY(track.box) + track.vy * elapsed - CenterY(box);
    return std::hypot(dx, dy);
}
}  // namespace

TrackSet Tracker::Update(const DetectionSet& detections) {
    if (detections.sensor_timestamp_ns <= current_.sensor_timestamp_ns &&
        current_.sensor_timestamp_ns != 0) {
        return current_;
    }
    std::vector<ProjectedDetection> projected;
    projected.reserve(detections.detections.size());
    for (const auto& detection : detections.detections) {
        if (auto mapped = geometry_.ToPanorama(detection)) projected.push_back(*mapped);
    }
    projected = Dedupe(std::move(projected));
    const auto elapsed_ns = detections.sensor_timestamp_ns - current_.sensor_timestamp_ns;
    const float elapsed = static_cast<float>(elapsed_ns) / kNsPerSecond;
    auto update = [&](std::vector<State>& states, DetectionClass kind, float max_distance) {
        for (auto& state : states) {
            state.age_ns += elapsed_ns;
            state.track.box.x += state.track.vx * elapsed;
            state.track.box.y += state.track.vy * elapsed;
        }
        std::vector<bool> matched(states.size(), false);
        for (float threshold : {kHighConfidence, kLowConfidence}) {
            for (const auto& detection : projected) {
                if (detection.kind != kind || detection.confidence < threshold ||
                    (threshold == kLowConfidence && detection.confidence >= kHighConfidence)) {
                    continue;
                }
                std::size_t best = states.size();
                float distance = max_distance;
                for (std::size_t i = 0; i < states.size(); ++i) {
                    if (matched[i]) continue;
                    const float candidate = Distance(states[i].track, detection.box, 0);
                    if (candidate < distance) {
                        distance = candidate;
                        best = i;
                    }
                }
                if (best != states.size()) {
                    auto& state = states[best];
                    const float dt = static_cast<float>(detections.sensor_timestamp_ns - state.observed_ns) /
                                     kNsPerSecond;
                    if (dt > 0) {
                        state.track.vx = (CenterX(detection.box) - CenterX(state.track.box) +
                                          state.track.vx * elapsed) / dt;
                        state.track.vy = (CenterY(detection.box) - CenterY(state.track.box) +
                                          state.track.vy * elapsed) / dt;
                    }
                    state.track.box = detection.box;
                    state.track.confidence = detection.confidence;
                    state.observed_ns = detections.sensor_timestamp_ns;
                    state.age_ns = 0;
                    matched[best] = true;
                } else if (threshold == kHighConfidence) {
                    states.push_back({{next_id_++, kind, detection.box, 0, 0,
                                       detection.confidence}, detections.sensor_timestamp_ns, 0});
                    matched.push_back(true);
                }
            }
        }
        std::erase_if(states, [](const State& state) { return state.age_ns > kTrackLifetimeNs; });
    };
    update(persons_, DetectionClass::kPerson, kMaxPersonDistance);
    update(balls_, DetectionClass::kBall, kMaxBallDistance);
    current_ = {detections.pair_id, detections.sensor_timestamp_ns, {}, std::nullopt};
    for (const auto& state : persons_) current_.persons.push_back(state.track);
    if (!balls_.empty()) {
        const auto best = std::ranges::max_element(balls_, {}, [](const State& state) {
            return state.track.confidence;
        });
        current_.ball = best->track;
    }
    return current_;
}

}  // namespace sst::vision

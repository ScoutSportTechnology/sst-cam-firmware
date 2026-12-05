#include "domain/vision/services/tracker.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <ranges>

#include "domain/vision/services/assignment.hpp"
#include "domain/vision/services/dedupe.hpp"

namespace sst::vision {
namespace {
constexpr float kNsPerSecond = 1'000'000'000.0F;
constexpr std::uint64_t kTrackLifetimeNs = 500'000'000;
constexpr float kHighConfidence = 0.6F;
constexpr float kLowConfidence = 0.2F;
constexpr std::uint64_t kPersonLifetimeNs = 1'000'000'000;
constexpr std::uint64_t kTentativeLifetimeNs = 100'000'000;
constexpr float kMaxPersonDistance = 140.0F;
constexpr float kFreshMatchIntervalSeconds = 0.1F;
constexpr float kFreshGapSpeed = 1100.0F;
constexpr float kMaxBallDistance = 220.0F;
constexpr float kMaxBallSpeed = 3000.0F;  // pixels/s; reject 1 ms jumps across the field
constexpr float kMotionTieBreak = 0.25F;
constexpr float kBirthDuplicateTolerance = 0.1F;
constexpr float kCenterTieBreak = 0.01F;
constexpr float kHalf = 0.5F;

auto CenterX(const DetectionBox& box) -> float { return box.x + box.w * kHalf; }
auto CenterY(const DetectionBox& box) -> float { return box.y + box.h * kHalf; }

auto Overlap(const DetectionBox& left, const DetectionBox& right) -> float {
    const float width =
        std::max(0.0F, std::min(left.x + left.w, right.x + right.w) - std::max(left.x, right.x));
    const float height =
        std::max(0.0F, std::min(left.y + left.h, right.y + right.h) - std::max(left.y, right.y));
    const float intersection = width * height;
    const float area = left.w * left.h + right.w * right.h - intersection;
    return area > 0 ? intersection / area : 0;
}

auto Distance(const Track& track, const DetectionBox& box, float elapsed) -> float {
    const float delta_x = CenterX(track.box) + track.vx * elapsed - CenterX(box);
    const float delta_y = CenterY(track.box) + track.vy * elapsed - CenterY(box);
    return std::hypot(delta_x, delta_y);
}
}  // namespace

auto Tracker::Update(const DetectionSet& detections) -> TrackSet {
    if (person_updates_ != 0 && detections.sensor_timestamp_ns <= current_.sensor_timestamp_ns) {
        return current_;
    }
    std::vector<ProjectedDetection> projected;
    projected.reserve(detections.detections.size());
    for (const auto& detection : detections.detections) {
        if (auto mapped = geometry_.ToPanorama(detection)) {
            projected.push_back(*mapped);
        }
    }
    const auto elapsed_ns = detections.sensor_timestamp_ns - current_.sensor_timestamp_ns;
    std::vector<Track> predicted;
    for (const auto& state : persons_) {
        if (state.confirmed &&
            detections.sensor_timestamp_ns - state.observed_ns <= kPersonLifetimeNs) {
            auto filter = state.filter;
            filter.Predict(static_cast<float>(elapsed_ns) / kNsPerSecond);
            auto track = state.track;
            track.box = filter.box();
            predicted.push_back(track);
        }
    }
    // Declared split geometry proves correspondence; the estimated rig keeps prediction support.
    auto person_views = geometry_.MaxReprojectionErrorPx() ? FuseSplitViews(projected, geometry_)
                                                           : FusePersons(projected, predicted);
    auto ball_views = Dedupe(std::move(projected));
    UpdatePersons(person_views, detections.sensor_timestamp_ns);
    UpdateClass(
        balls_, ball_views,
        {DetectionClass::kBall, kMaxBallDistance, detections.sensor_timestamp_ns, elapsed_ns});
    current_ = {detections.pair_id, detections.sensor_timestamp_ns, {}, std::nullopt};
    for (const auto& state : persons_) {
        if (state.confirmed &&
            detections.sensor_timestamp_ns - state.observed_ns <= kTrackLifetimeNs) {
            current_.persons.push_back(state.track);
        }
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

auto Tracker::UpdatePersons(const std::vector<ProjectedDetection>& projected,
                            std::uint64_t timestamp_ns) -> void {
    const auto elapsed_ns = timestamp_ns - current_.sensor_timestamp_ns;
    ++person_updates_;
    std::erase_if(persons_, [&](const PersonState& state) {
        return timestamp_ns - state.observed_ns >
               (state.confirmed ? kPersonLifetimeNs : kTentativeLifetimeNs);
    });
    for (auto& state : persons_) {
        state.filter.Predict(static_cast<float>(elapsed_ns) / kNsPerSecond);
        state.track.box = state.filter.box();
        state.track.vx = state.filter.vx();
        state.track.vy = state.filter.vy();
    }
    PersonMatches matches{std::vector<bool>(projected.size(), false),
                          std::vector<bool>(persons_.size(), false)};
    for (const bool high : {true, false}) {
        AssociatePersons(projected, timestamp_ns, high, matches);
    }
    BirthPersons(projected, timestamp_ns, matches.used);
}

auto Tracker::AssociatePersons(const std::vector<ProjectedDetection>& projected,
                               std::uint64_t timestamp_ns, bool high,
                               PersonMatches& matches) -> void {
    std::vector<std::size_t> observations;
    for (std::size_t index = 0; index < projected.size(); ++index) {
        const auto& detection = projected[index];
        if (detection.kind == DetectionClass::kPerson && !matches.used[index] &&
            (high ? detection.confidence >= kHighConfidence
                  : detection.confidence >= kLowConfidence &&
                        detection.confidence < kHighConfidence)) {
            observations.push_back(index);
        }
    }
    std::vector<std::size_t> candidates;
    for (std::size_t index = 0; index < persons_.size(); ++index) {
        if (!matches.matched[index] && (high || persons_[index].confirmed)) {
            candidates.push_back(index);
        }
    }
    if (candidates.empty() || observations.empty()) {
        return;
    }
    const auto scores = PersonScores(projected, candidates, observations, timestamp_ns);
    const auto assignment = BestAssignment(scores);
    for (std::size_t column = 1; column <= observations.size(); ++column) {
        const auto row = assignment[column];
        if (row == 0 || scores[row - 1][column - 1] <= 0) {
            continue;
        }
        const auto index = candidates[row - 1];
        auto& state = persons_[index];
        const auto observation = observations[column - 1];
        state.filter.Correct(projected[observation].box);
        if (projected[observation].role != DetectionRole::kUnknown) {
            state.role = projected[observation].role;
        }
        state.track.box = state.filter.box();
        state.track.vx = state.filter.vx();
        state.track.vy = state.filter.vy();
        state.track.confidence = projected[observation].confidence;
        state.observed_ns = timestamp_ns;
        state.hits++;
        state.confirmed = state.confirmed || state.hits >= 2;
        if (state.confirmed) {
            last_confirmed_ns_ = timestamp_ns;
        }
        matches.matched[index] = true;
        matches.used[observation] = true;
    }
}

auto Tracker::PersonScores(const std::vector<ProjectedDetection>& projected,
                           const std::vector<std::size_t>& candidates,
                           const std::vector<std::size_t>& observations,
                           std::uint64_t timestamp_ns) const -> std::vector<std::vector<double>> {
    std::vector<std::vector<double>> scores(
        candidates.size(), std::vector<double>(observations.size() + candidates.size(), 0));
    for (std::size_t row = 0; row < candidates.size(); ++row) {
        const auto& state = persons_[candidates[row]];
        const auto& predicted = state.track.box;
        for (std::size_t column = 0; column < observations.size(); ++column) {
            const auto& detection = projected[observations[column]];
            if (state.role != DetectionRole::kUnknown &&
                detection.role != DetectionRole::kUnknown && state.role != detection.role) {
                continue;
            }
            const auto& box = detection.box;
            const float distance =
                std::hypot(CenterX(predicted) - CenterX(box), CenterY(predicted) - CenterY(box));
            const float observed_seconds =
                static_cast<float>(timestamp_ns - state.observed_ns) / kNsPerSecond;
            if (distance > kMaxPersonDistance ||
                (Overlap(predicted, box) == 0 && observed_seconds <= kFreshMatchIntervalSeconds &&
                 distance > kFreshGapSpeed * observed_seconds)) {
                continue;
            }
            const float normalized = distance / std::max(predicted.w, predicted.h);
            scores[row][column] = static_cast<double>(candidates.size()) + 2 +
                                  Overlap(predicted, box) - normalized * kCenterTieBreak;
        }
    }
    return scores;
}

auto Tracker::BirthPersons(const std::vector<ProjectedDetection>& projected,
                           std::uint64_t timestamp_ns, const std::vector<bool>& used) -> void {
    std::vector<ProjectedDetection> accepted;
    for (std::size_t index = 0; index < projected.size(); ++index) {
        if (used[index] && projected[index].kind == DetectionClass::kPerson) {
            accepted.push_back(projected[index]);
        }
    }
    for (std::size_t index = 0; index < projected.size(); ++index) {
        const auto& detection = projected[index];
        if (used[index] || detection.kind != DetectionClass::kPerson ||
            detection.confidence < kHighConfidence) {
            continue;
        }
        if (std::ranges::any_of(accepted, [&](const ProjectedDetection& kept) {
                const auto& box = kept.box;
                return kept.camera == detection.camera &&
                       std::abs(CenterX(box) - CenterX(detection.box)) <
                           std::min(box.w, detection.box.w) * kBirthDuplicateTolerance &&
                       std::abs(CenterY(box) - CenterY(detection.box)) <
                           std::min(box.h, detection.box.h) * kBirthDuplicateTolerance;
            })) {
            continue;
        }
        const bool immediate = person_updates_ == 1;
        persons_.push_back(
            {{next_id_++, DetectionClass::kPerson, detection.box, 0, 0, detection.confidence},
             PersonKalman(detection.box),
             detection.role,
             timestamp_ns,
             1,
             immediate});
        if (immediate) {
            last_confirmed_ns_ = timestamp_ns;
        }
        accepted.push_back(detection);
    }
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

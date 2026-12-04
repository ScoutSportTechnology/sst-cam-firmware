#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "domain/vision/models/detection-set.hpp"
#include "domain/vision/models/track-set.hpp"
#include "domain/vision/services/person-kalman.hpp"
#include "vision/ports/camera-geometry.hpp"

namespace sst::vision {

class Tracker {
   public:
    explicit Tracker(const ICameraGeometry& geometry) : geometry_(geometry) {}
    auto Update(const DetectionSet& detections) -> TrackSet;

   private:
    struct State {
        Track track;
        DetectionBox observed_box;
        std::uint64_t observed_ns{0};
        std::uint64_t age_ns{0};
        bool velocity_established{false};
    };

    struct PersonState {
        Track track;
        PersonKalman filter;
        std::uint64_t observed_ns;
        std::uint32_t hits{1};
        bool confirmed{false};
    };

    auto UpdatePersons(const std::vector<ProjectedDetection>& projected, std::uint64_t timestamp_ns,
                       std::uint64_t elapsed_ns) -> void;
    struct PersonMatches {
        std::vector<bool> used;
        std::vector<bool> matched;
    };
    auto AssociatePersons(const std::vector<ProjectedDetection>& projected,
                          std::uint64_t timestamp_ns, bool high, PersonMatches& matches) -> void;
    [[nodiscard]] auto PersonScores(const std::vector<ProjectedDetection>& projected,
                                    const std::vector<std::size_t>& candidates,
                                    const std::vector<std::size_t>& observations) const
        -> std::vector<std::vector<double>>;
    auto BirthPersons(const std::vector<ProjectedDetection>& projected, std::uint64_t timestamp_ns,
                      std::uint64_t elapsed_ns, const std::vector<bool>& used) -> void;

    struct AssociationContext {
        DetectionClass kind;
        float max_distance;
        std::uint64_t timestamp_ns;
        std::uint64_t elapsed_ns;
    };

    auto UpdateClass(std::vector<State>& states, const std::vector<ProjectedDetection>& projected,
                     AssociationContext context) -> void;
    auto MatchDetections(std::vector<State>& states,
                         const std::vector<ProjectedDetection>& projected,
                         AssociationContext context) -> void;
    struct MatchState {
        std::vector<bool> matched;
        std::vector<bool> used;
        std::vector<DetectionBox> accepted;
    };
    auto MatchPass(std::vector<State>& states, const std::vector<ProjectedDetection>& projected,
                   AssociationContext context, float threshold, MatchState& match) -> void;
    [[nodiscard]] static auto BestMatch(
        const std::vector<State>& states, const std::vector<ProjectedDetection>& projected,
        AssociationContext context, float threshold,
        const MatchState& match) -> std::pair<std::size_t, std::size_t>;

    const ICameraGeometry& geometry_;
    std::vector<PersonState> persons_;
    std::uint32_t person_updates_{0};
    std::uint64_t last_confirmed_ns_{0};
    std::vector<State> balls_;
    std::uint64_t next_id_{1};
    TrackSet current_;
};

}  // namespace sst::vision

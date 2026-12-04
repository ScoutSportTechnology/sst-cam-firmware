#pragma once

#include <cstdint>
#include <vector>

#include "domain/vision/models/detection-set.hpp"
#include "domain/vision/models/track-set.hpp"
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
    auto MatchPass(std::vector<State>& states, const std::vector<ProjectedDetection>& projected,
                   AssociationContext context, float threshold, std::vector<bool>& matched,
                   std::vector<DetectionBox>& accepted) -> void;
    [[nodiscard]] static auto Nearest(const std::vector<State>& states,
                                      const std::vector<bool>& matched, const DetectionBox& box,
                                      AssociationContext context) -> std::size_t;

    const ICameraGeometry& geometry_;
    std::vector<State> persons_;
    std::vector<State> balls_;
    std::uint64_t next_id_{1};
    TrackSet current_;
};

}  // namespace sst::vision

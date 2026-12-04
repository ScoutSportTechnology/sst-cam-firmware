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
        std::uint64_t observed_ns{0};
        std::uint64_t age_ns{0};
    };

    struct AssociationContext {
        DetectionClass kind;
        float max_distance;
        std::uint64_t timestamp_ns;
        std::uint64_t elapsed_ns;
    };

    auto UpdateClass(std::vector<State>& states, const std::vector<ProjectedDetection>& projected,
                     AssociationContext context) -> void;

    const ICameraGeometry& geometry_;
    std::vector<State> persons_;
    std::vector<State> balls_;
    std::uint64_t next_id_{1};
    TrackSet current_;
};

}  // namespace sst::vision

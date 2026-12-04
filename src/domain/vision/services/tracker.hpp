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
    TrackSet Update(const DetectionSet& detections);

   private:
    struct State {
        Track track;
        std::uint64_t observed_ns{0};
        std::uint64_t age_ns{0};
    };

    const ICameraGeometry& geometry_;
    std::vector<State> persons_;
    std::vector<State> balls_;
    std::uint64_t next_id_{1};
    TrackSet current_;
};

}  // namespace sst::vision

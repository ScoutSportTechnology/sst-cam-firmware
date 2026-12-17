#pragma once

#include "domain/vision/models/detection-set.hpp"
#include "domain/vision/models/track-set.hpp"

namespace sst::vision {

class ITracker {
   public:
    virtual ~ITracker() = default;
    virtual auto Update(const DetectionSet& detections) -> TrackSet = 0;
    virtual auto Reset() -> void = 0;
};

}  // namespace sst::vision

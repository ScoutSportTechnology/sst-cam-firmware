#pragma once

#include "app/vision/ports/tracker.hpp"
#include "domain/vision/services/tracker.hpp"

namespace sst::vision {

class DomainTracker final : public ITracker {
   public:
    explicit DomainTracker(const ICameraGeometry& geometry) : tracker_(geometry) {}
    auto Update(const DetectionSet& detections) -> TrackSet override {
        return tracker_.Update(detections);
    }

   private:
    Tracker tracker_;
};

}  // namespace sst::vision

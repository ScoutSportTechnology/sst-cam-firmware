#pragma once

#include <memory>

#include "app/vision/ports/tracker.hpp"
#include "domain/vision/services/tracker.hpp"

namespace sst::vision {

class DomainTracker final : public ITracker {
   public:
    explicit DomainTracker(const ICameraGeometry& geometry)
        : geometry_(geometry), tracker_(std::make_unique<Tracker>(geometry)) {}
    auto Update(const DetectionSet& detections) -> TrackSet override {
        return tracker_->Update(detections);
    }
    auto Reset() -> void override { tracker_ = std::make_unique<Tracker>(geometry_); }

   private:
    const ICameraGeometry& geometry_;
    std::unique_ptr<Tracker> tracker_;
};

}  // namespace sst::vision

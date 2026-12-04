#pragma once

#include <optional>

#include "domain/vision/models/detection.hpp"
#include "domain/vision/models/projected-detection.hpp"

namespace sst::vision {

class ICameraGeometry {
   public:
    virtual ~ICameraGeometry() = default;
    virtual std::optional<ProjectedDetection> ToPanorama(const Detection& detection) const = 0;
};

}  // namespace sst::vision

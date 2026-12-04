#pragma once

#include <optional>

#include "domain/vision/models/detection.hpp"
#include "domain/vision/models/projected-detection.hpp"

namespace sst::vision {

class ICameraGeometry {
   public:
    virtual ~ICameraGeometry() = default;
    [[nodiscard]] virtual auto ToPanorama(const Detection& detection) const
        -> std::optional<ProjectedDetection> = 0;
};

}  // namespace sst::vision

#pragma once

#include <cmath>

#include "vision/ports/camera-geometry.hpp"

namespace sst::vision {

// Approximate 72-degree rig: the 180-pixel overlap is an offline split only, not calibration.
class RigEstimateGeometry final : public ICameraGeometry {
   public:
    std::optional<ProjectedDetection> ToPanorama(const Detection& detection) const override {
        const auto& box = detection.box;
        if (detection.camera > 1 || !std::isfinite(box.x) || !std::isfinite(box.y) ||
            !std::isfinite(box.w) || !std::isfinite(box.h) || !std::isfinite(detection.confidence) ||
            box.x < 0 || box.y < 0 || box.w <= 0 || box.h <= 0 || box.x + box.w > 3840 ||
            box.y + box.h > 2160 || detection.confidence < 0 || detection.confidence > 1) {
            return std::nullopt;
        }
        auto result = ProjectedDetection{detection.camera, detection.kind, detection.role,
                                         box, detection.confidence};
        if (detection.camera == 1) result.box.x += 3660;
        return result;
    }
};

}  // namespace sst::vision

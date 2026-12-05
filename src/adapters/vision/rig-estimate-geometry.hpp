#pragma once

#include <cmath>

#include "vision/ports/camera-geometry.hpp"

namespace sst::vision {

// Approximate 72-degree rig: the 180-pixel overlap is an offline split only, not calibration.
class RigEstimateGeometry final : public ICameraGeometry {
   public:
    [[nodiscard]] auto ToPanorama(const Detection& detection) const
        -> std::optional<ProjectedDetection> override {
        constexpr float kCameraWidth = 3840;
        constexpr float kCameraHeight = 2160;
        constexpr float kSecondCameraOffset = 3660;
        const auto& box = detection.box;
        if (detection.camera > 1 || !std::isfinite(box.x) || !std::isfinite(box.y) ||
            !std::isfinite(box.w) || !std::isfinite(box.h) ||
            !std::isfinite(detection.confidence) || box.x < 0 || box.y < 0 || box.w <= 0 ||
            box.h <= 0 || box.x + box.w > kCameraWidth || box.y + box.h > kCameraHeight ||
            detection.confidence < 0 || detection.confidence > 1) {
            return std::nullopt;
        }
        auto result = ProjectedDetection{detection.camera, detection.kind, detection.role, box,
                                         detection.confidence};
        if (detection.camera == 1) {
            result.box.x += kSecondCameraOffset;
        }
        return result;
    }
};

}  // namespace sst::vision

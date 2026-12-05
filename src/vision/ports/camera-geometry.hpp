#pragma once

#include <cstdint>
#include <optional>

#include "domain/vision/models/detection.hpp"
#include "domain/vision/models/projected-detection.hpp"

namespace sst::vision {

struct CameraFrameBounds {
    int width;
    int height;
    int offset_x;
    int offset_y;
};

class ICameraGeometry {
   public:
    virtual ~ICameraGeometry() = default;
    [[nodiscard]] virtual auto ToPanorama(const Detection& detection) const
        -> std::optional<ProjectedDetection> = 0;
    [[nodiscard]] virtual auto MaxReprojectionErrorPx() const -> std::optional<float> {
        return std::nullopt;
    }
    // Declared 1-sigma per-axis localisation noise of the observations (pixels).
    [[nodiscard]] virtual auto ObservationJitterPx() const -> float { return 0; }
    [[nodiscard]] virtual auto CameraBounds(std::uint16_t /*camera*/) const
        -> std::optional<CameraFrameBounds> {
        return std::nullopt;
    }
};

}  // namespace sst::vision

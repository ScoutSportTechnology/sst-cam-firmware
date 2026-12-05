#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <stdexcept>

#include "vision/ports/camera-geometry.hpp"

namespace sst::vision {

struct ReplaySplitMetadata {
    int width;
    int height;
    float max_reprojection_error_px;
    std::array<CameraFrameBounds, 2> cameras;
    float observation_jitter_px;  // declared per-axis detection noise (1 sigma)
};

// Replay-only affine split; the physical rig requires measured calibration.
class ReplaySplitGeometry final : public ICameraGeometry {
   public:
    explicit ReplaySplitGeometry(ReplaySplitMetadata metadata) : metadata_(metadata) {
        constexpr int kPanoramaWidth = 7500;
        constexpr int kPanoramaHeight = 2160;
        constexpr int kCameraWidth = 3840;
        constexpr int kRightOffset = 3660;
        const auto& left = metadata_.cameras[0];
        const auto& right = metadata_.cameras[1];
        if (metadata_.width != kPanoramaWidth || metadata_.height != kPanoramaHeight ||
            !std::isfinite(metadata_.max_reprojection_error_px) ||
            metadata_.max_reprojection_error_px < 0 ||
            !std::isfinite(metadata_.observation_jitter_px) ||
            metadata_.observation_jitter_px < 0 || left.width != kCameraWidth ||
            left.height != kPanoramaHeight || left.offset_x != 0 || left.offset_y != 0 ||
            right.width != kCameraWidth || right.height != kPanoramaHeight ||
            right.offset_x != kRightOffset || right.offset_y != 0) {
            throw std::invalid_argument("invalid replay split geometry");
        }
    }

    [[nodiscard]] auto ToPanorama(const Detection& detection) const
        -> std::optional<ProjectedDetection> override {
        if (detection.camera >= metadata_.cameras.size()) {
            return std::nullopt;
        }
        const auto& camera = metadata_.cameras[detection.camera];
        const auto& box = detection.box;
        if (!std::isfinite(box.x) || !std::isfinite(box.y) || !std::isfinite(box.w) ||
            !std::isfinite(box.h) || !std::isfinite(detection.confidence) || box.x < 0 ||
            box.y < 0 || box.w <= 0 || box.h <= 0 ||
            box.x + box.w > static_cast<float>(camera.width) ||
            box.y + box.h > static_cast<float>(camera.height) || detection.confidence < 0 ||
            detection.confidence > 1) {
            return std::nullopt;
        }
        auto result = ProjectedDetection{detection.camera, detection.kind, detection.role, box,
                                         detection.confidence};
        result.box.x += static_cast<float>(camera.offset_x);
        result.box.y += static_cast<float>(camera.offset_y);
        return result;
    }

    [[nodiscard]] auto MaxReprojectionErrorPx() const -> std::optional<float> override {
        return metadata_.max_reprojection_error_px;
    }
    [[nodiscard]] auto ObservationJitterPx() const -> float override {
        return metadata_.observation_jitter_px;
    }
    [[nodiscard]] auto CameraBounds(std::uint16_t camera) const
        -> std::optional<CameraFrameBounds> override {
        if (camera >= metadata_.cameras.size()) {
            return std::nullopt;
        }
        return metadata_.cameras[camera];
    }

   private:
    ReplaySplitMetadata metadata_;
};

}  // namespace sst::vision

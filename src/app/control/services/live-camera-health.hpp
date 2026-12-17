#pragma once

#include <cstdint>
#include <optional>

#include "app/control/services/startup-preflight.hpp"
#include "app/pipeline/ports/live-pipeline.hpp"

namespace sst::control {

[[nodiscard]] inline auto LiveCameraHealth(
    const sst::pipeline::ILivePipeline& pipeline, const StartupPreflight& startup, bool hybrid_fuse,
    std::uint32_t index) -> std::optional<sst_cam::CameraHealth> {
    return (hybrid_fuse || pipeline.IsRunning()) ? pipeline.CameraHealth(index)
                                                 : startup.CameraHealth(index);
}

}  // namespace sst::control

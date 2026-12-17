#pragma once

#include <cstddef>
#include <optional>

#include "app/pipeline/ports/frame-snapshot-source.hpp"
#include "bluetooth.pb.h"

namespace sst::pipeline {

class ILivePipeline : public IFrameSnapshotSource {
   public:
    ~ILivePipeline() override = default;
    virtual auto Start() -> bool = 0;
    virtual auto Stop() -> void = 0;
    [[nodiscard]] virtual auto IsRunning() const -> bool = 0;
    [[nodiscard]] virtual auto CameraHealth(std::size_t camera_index) const
        -> std::optional<sst_cam::CameraHealth> = 0;
};

}  // namespace sst::pipeline

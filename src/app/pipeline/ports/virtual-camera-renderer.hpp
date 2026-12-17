#pragma once

#include <optional>

#include "domain/capture/models/frame.hpp"
#include "domain/pipeline/services/frame-pair-synchronizer.hpp"
#include "domain/vision/models/track-set.hpp"

namespace sst::pipeline {

class IVirtualCameraRenderer {
   public:
    virtual ~IVirtualCameraRenderer() = default;
    virtual auto Render(const FramePair& pair, const sst::vision::VirtualCameraPose& pose)
        -> std::optional<sst::capture::Frame> = 0;
};

}  // namespace sst::pipeline

#pragma once

#include <cstdint>
#include <functional>

#include "app/pipeline/ports/virtual-camera-renderer.hpp"
#include "app/processing/ports/postprocessor.hpp"

namespace sst::adapters::processing {

class CpuVirtualCameraRenderer final : public sst::pipeline::IVirtualCameraRenderer {
   public:
    using SurfaceCopy = std::function<sst::capture::Frame(const sst::capture::VideoSurface&)>;
    CpuVirtualCameraRenderer(sst::processing::IPostprocessor& postprocessor,
                             std::uint32_t output_width, std::uint32_t output_height,
                             SurfaceCopy copy = {});
    auto Render(const sst::pipeline::FramePair& pair,
                const sst::vision::VirtualCameraPose& pose)
        -> std::optional<sst::capture::Frame> override;

   private:
    sst::processing::IPostprocessor& postprocessor_;
    std::uint32_t output_width_;
    std::uint32_t output_height_;
    SurfaceCopy copy_;
};

}  // namespace sst::adapters::processing

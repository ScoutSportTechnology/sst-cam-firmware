#include "adapters/processing/opencv/cpu-virtual-camera-renderer.hpp"

#include <cuda_runtime_api.h>
#include <dlfcn.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "domain/processing/models/crop-rect.hpp"

namespace sst::adapters::processing {
namespace {
constexpr float kCameraWidth = 3840.F;
constexpr float kCameraOneOffset = 3660.F;
constexpr float kCameraHeight = 2160.F;
constexpr float kNv12Alignment = 2.F;

// The borrowed planes are released with the surface; own both before returning.
auto CopySurface(const sst::capture::VideoSurface& surface) -> sst::capture::Frame {
    surface.WaitForProducer();
    const auto width = surface.geometry.width;
    const auto height = surface.geometry.height;
    if (width == 0 || height == 0 || width % 2 != 0 || height % 2 != 0 || surface.luma == nullptr ||
        surface.chroma == nullptr || surface.luma_pitch < static_cast<int>(width) ||
        surface.chroma_pitch < static_cast<int>(width)) {
        throw std::invalid_argument("pose renderer requires pitched NV12 camera surface");
    }
    const auto luma_bytes = static_cast<std::size_t>(width) * height;
    auto pixels = std::make_shared<std::vector<std::uint8_t>>(luma_bytes * 3 / 2);
    // Load on demand: offline tests use an injected CPU copier and do not need
    // the target-only CUDA runtime in the qemu sysroot.
    using Copy2D = cudaError_t (*)(void*, std::size_t, const void*, std::size_t, std::size_t,
                                   std::size_t, cudaMemcpyKind);
    void* runtime = dlopen("libcudart.so.13", RTLD_NOW | RTLD_LOCAL);
    if (runtime == nullptr) {
        throw std::runtime_error("pose renderer CUDA runtime unavailable");
    }
    const auto close = std::unique_ptr<void, decltype(&dlclose)>(runtime, &dlclose);
    const auto copy = reinterpret_cast<Copy2D>(dlsym(runtime, "cudaMemcpy2D"));
    if (copy == nullptr ||
        copy(pixels->data(), width, surface.luma, surface.luma_pitch, width, height,
             cudaMemcpyDeviceToHost) != cudaSuccess ||
        copy(pixels->data() + luma_bytes, width, surface.chroma, surface.chroma_pitch, width,
             height / 2, cudaMemcpyDeviceToHost) != cudaSuccess) {
        throw std::runtime_error("pose renderer NV12 GPU copy failed");
    }
    sst::capture::Frame frame;
    frame.format = sst::common::PixelFormat::NV12;
    frame.memory = sst::common::MemoryType::CPU;
    frame.geometry = surface.geometry;
    frame.captured_at = std::chrono::steady_clock::now();
    frame.planes = {{width, pixels->data(), luma_bytes},
                    {width, pixels->data() + luma_bytes, luma_bytes / 2}};
    frame.owner = std::move(pixels);
    return frame;
}
}  // namespace

// NOLINTBEGIN(bugprone-easily-swappable-parameters) // floor-ok: width/height by name
CpuVirtualCameraRenderer::CpuVirtualCameraRenderer(sst::processing::IPostprocessor& postprocessor,
                                                   std::uint32_t output_width,
                                                   std::uint32_t output_height, SurfaceCopy copy)
    : postprocessor_(postprocessor),
      output_width_(output_width),
      output_height_(output_height),
      copy_(copy ? std::move(copy) : CopySurface) {}
// NOLINTEND(bugprone-easily-swappable-parameters)

auto CpuVirtualCameraRenderer::Render(const sst::pipeline::FramePair& pair,
                                      const sst::vision::VirtualCameraPose& pose)
    -> std::optional<sst::capture::Frame> {
    if (output_width_ == 0 || output_height_ == 0 || !std::isfinite(pose.center_x) ||
        !std::isfinite(pose.center_y) || !std::isfinite(pose.crop_width) || pose.crop_width <= 0) {
        return std::nullopt;
    }
    const bool camera_zero = pose.center_x <= kCameraWidth;
    const auto& surface = camera_zero ? pair.cam0 : pair.cam1;
    if (surface.geometry.width < 2 || surface.geometry.height < 2 || surface.luma == nullptr ||
        surface.chroma == nullptr) {
        return std::nullopt;
    }
    const float local_x = (pose.center_x - (camera_zero ? 0.F : kCameraOneOffset)) *
                          static_cast<float>(surface.geometry.width) / kCameraWidth;
    const float local_y =
        pose.center_y * static_cast<float>(surface.geometry.height) / kCameraHeight;
    const float scaled_width =
        pose.crop_width * static_cast<float>(surface.geometry.width) / kCameraWidth;
    const float scaled_height =
        scaled_width * static_cast<float>(output_height_) / static_cast<float>(output_width_);
    const auto even_extent = [](float value, std::uint32_t maximum) {
        return std::max(
            2U, std::min(maximum & ~1U,
                         static_cast<std::uint32_t>(std::floor(value / kNv12Alignment)) * 2U));
    };
    const auto width = even_extent(
        std::min(scaled_width, static_cast<float>(surface.geometry.width)), surface.geometry.width);
    const auto height =
        even_extent(std::min(scaled_height, static_cast<float>(surface.geometry.height)),
                    surface.geometry.height);
    const auto crop_x =
        static_cast<std::uint32_t>(std::clamp(local_x - static_cast<float>(width) / 2.F, 0.F,
                                              static_cast<float>(surface.geometry.width - width))) &
        ~1U;
    const auto crop_y = static_cast<std::uint32_t>(
                            std::clamp(local_y - static_cast<float>(height) / 2.F, 0.F,
                                       static_cast<float>(surface.geometry.height - height))) &
                        ~1U;
    try {
        auto source = copy_(surface);
        source.captured_at = sst::common::Timestamp(pair.pts);
        return postprocessor_.Process(source, {crop_x, crop_y, width, height});
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

}  // namespace sst::adapters::processing

#include "app/vision/services/detector-still.hpp"

#include <cuda_runtime.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "adapters/vision/tensorrt-detector.hpp"

namespace sst::vision {
namespace {
auto Check(cudaError_t code, const char* operation) -> void {
    if (code != cudaSuccess) {
        throw std::runtime_error(std::string(operation) + ": " + cudaGetErrorString(code));
    }
}
}  // namespace

auto RunDetectorStill(
    const std::string& engine_path,  // NOLINT(bugprone-easily-swappable-parameters) // floor-ok:
                                     // engine then image CLI contract
    const std::string& image_path,   // NOLINT(bugprone-easily-swappable-parameters) // floor-ok:
                                     // engine then image CLI contract
    std::ostream& output) -> int {
    TensorRtDetector detector(engine_path);
    const cv::Mat image = cv::imread(image_path, cv::IMREAD_COLOR);
    if (image.empty() || image.cols % 2 != 0 || image.rows % 2 != 0) {
        throw std::invalid_argument("detector still requires an even-sized readable color image");
    }
    cv::Mat i420;
    cv::cvtColor(image, i420, cv::COLOR_BGR2YUV_I420);
    const std::size_t luma_bytes = static_cast<std::size_t>(image.cols) * image.rows;
    const std::size_t uv_bytes = luma_bytes / 2;
    std::vector<std::uint8_t> nv12(luma_bytes + uv_bytes);
    std::copy_n(i420.ptr<std::uint8_t>(), luma_bytes, nv12.begin());
    const auto* chroma_u = i420.ptr<std::uint8_t>() + luma_bytes;
    const auto* chroma_v = chroma_u + uv_bytes / 2;
    for (std::size_t i = 0; i < uv_bytes / 2; ++i) {
        nv12[luma_bytes + i * 2] = chroma_u[i];
        nv12[luma_bytes + i * 2 + 1] = chroma_v[i];
    }
    void* device = nullptr;
    Check(cudaMalloc(&device, luma_bytes + uv_bytes), "allocate still NV12");
    const std::shared_ptr<void> owner(device, [](void* ptr) { (void)cudaFree(ptr); });
    Check(cudaMemcpy(device, nv12.data(), luma_bytes + uv_bytes, cudaMemcpyHostToDevice),
          "copy still NV12");
    sst::pipeline::FramePair pair;
    pair.cam0.owner = owner;
    pair.cam0.camera_index = 0;
    pair.cam0.geometry = {.width = static_cast<std::uint32_t>(image.cols),
                          .height = static_cast<std::uint32_t>(image.rows)};
    pair.cam0.format = sst::common::PixelFormat::NV12;
    pair.cam0.luma = device;
    pair.cam0.chroma = static_cast<std::uint8_t*>(device) + luma_bytes;
    pair.cam0.luma_pitch = image.cols;
    pair.cam0.chroma_pitch = image.cols;
    pair.cam1 = pair.cam0;
    pair.cam1.camera_index = 1;
    std::size_t detections = 0;
    bool received = false;
    detector.SetResults([&](const DetectionSet& set) {
        received = true;
        detections += set.detections.size();
        for (const auto& detection : set.detections) {
            output << "person camera=" << detection.camera << " x=" << detection.box.x
                   << " y=" << detection.box.y << " w=" << detection.box.w
                   << " h=" << detection.box.h << " confidence=" << detection.confidence << '\n';
        }
    });
    try {
        if (!detector.Submit(0, pair) || !received) {
            throw std::runtime_error("detector returned no result for positive still");
        }
    } catch (...) {
        detector.SetResults({});
        throw;
    }
    detector.SetResults({});
    output << "detector_still detections=" << detections << '\n';
    return detections == 0 ? 1 : 0;
}
}  // namespace sst::vision

extern "C" auto RunTensorRtStill(const char* engine_path, const char* image_path,
                                 std::ostream* output) -> int {
    return sst::vision::RunDetectorStill(engine_path, image_path, *output);
}

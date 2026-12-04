#include "adapters/vision/tensorrt-detector.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace sst::vision {

auto TensorRtDetector::Decode(std::uint64_t pair_id, std::uint64_t sensor_timestamp_ns, int width,
                              int height, std::span<const float> dets,
                              std::span<const float> labels) -> DetectionSet {
    constexpr std::size_t kBatch = 2;
    constexpr std::size_t kBoxes = 300;
    constexpr std::size_t kClasses = 91;
    if (width <= 0 || height <= 0 || dets.size() != kBatch * kBoxes * 4 ||
        labels.size() != kBatch * kBoxes * kClasses) {
        throw std::invalid_argument("invalid TensorRT detection output shape or image geometry");
    }
    DetectionSet set{.pair_id = pair_id,
                     .sensor_timestamp_ns = sensor_timestamp_ns,
                     .source_id = "tensorrt",
                     .inference_latency_ns = 0,
                     .detections = {}};
    for (std::size_t camera = 0; camera < kBatch; ++camera) {
        for (std::size_t box = 0; box < kBoxes; ++box) {
            const auto index = camera * kBoxes + box;
            const float logit = labels[index * kClasses];
            if (!std::isfinite(logit) || logit < 0) continue;
            const float confidence = 1.0F / (1.0F + std::exp(-logit));
            const float* coords = dets.data() + index * 4;
            if (!std::all_of(coords, coords + 4, [](float v) { return std::isfinite(v); }) ||
                coords[0] < 0 || coords[0] > 1 || coords[1] < 0 || coords[1] > 1 ||
                coords[2] <= 0 || coords[2] > 1 || coords[3] <= 0 || coords[3] > 1) continue;
            const float fw = static_cast<float>(width);
            const float fh = static_cast<float>(height);
            const float left = std::clamp((coords[0] - coords[2] / 2) * fw, 0.F, fw);
            const float top = std::clamp((coords[1] - coords[3] / 2) * fh, 0.F, fh);
            const float right = std::clamp((coords[0] + coords[2] / 2) * fw, 0.F, fw);
            const float bottom = std::clamp((coords[1] + coords[3] / 2) * fh, 0.F, fh);
            if (right <= left || bottom <= top) continue;
            set.detections.push_back({.camera = static_cast<std::uint16_t>(camera),
                                      .kind = DetectionClass::kPerson,
                                      .role = DetectionRole::kUnknown,
                                      .box = {left, top, right - left, bottom - top},
                                      .confidence = confidence});
        }
    }
    return set;
}

}  // namespace sst::vision

#include "adapters/vision/synthetic-detector.hpp"

namespace sst::vision {

auto SyntheticDetector::Submit(std::uint64_t pair_id, const sst::pipeline::FramePair& pair)
    -> bool {
    DetectionSet set{.pair_id = pair_id,
                     .sensor_timestamp_ns = static_cast<std::uint64_t>(pair.pts.count()),
                     .source_id = "synthetic",
                     .inference_latency_ns = 0};
    for (std::uint16_t camera = 0; camera < 2; ++camera) {
        set.detections.push_back({.camera = camera,
                                  .kind = DetectionClass::kPerson,
                                  .role = DetectionRole::kPlayer,
                                  .box = {static_cast<float>(200 + (pair_id * 13) % 3200),
                                          static_cast<float>(400 + camera * 200), 60, 150},
                                  .confidence = 1.F});
        set.detections.push_back({.camera = camera,
                                  .kind = DetectionClass::kBall,
                                  .role = DetectionRole::kUnknown,
                                  .box = {static_cast<float>(100 + (pair_id * 17) % 3600),
                                          static_cast<float>(750 + camera * 100), 18, 18},
                                  .confidence = 1.F});
    }
    if (results_) {
        results_(std::move(set));
    }
    return true;
}

}  // namespace sst::vision

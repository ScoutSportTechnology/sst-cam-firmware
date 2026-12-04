#include "adapters/vision/synthetic-detector.hpp"

namespace sst::vision {
namespace {
constexpr std::uint64_t kPlayerStartX = 200;
constexpr std::uint64_t kPlayerStepX = 13;
constexpr std::uint64_t kPlayerTravelX = 3200;
constexpr std::uint64_t kPlayerStartY = 400;
constexpr std::uint64_t kPlayerCameraOffsetY = 200;
constexpr float kPlayerWidth = 60.F;
constexpr float kPlayerHeight = 150.F;
constexpr std::uint64_t kBallStartX = 100;
constexpr std::uint64_t kBallStepX = 17;
constexpr std::uint64_t kBallTravelX = 3600;
constexpr std::uint64_t kBallStartY = 750;
constexpr std::uint64_t kBallCameraOffsetY = 100;
constexpr float kBallSize = 18.F;
}  // namespace

auto SyntheticDetector::Submit(std::uint64_t pair_id,
                               const sst::pipeline::FramePair& pair) -> bool {
    DetectionSet set{.pair_id = pair_id,
                     .sensor_timestamp_ns = static_cast<std::uint64_t>(pair.pts.count()),
                     .source_id = "synthetic",
                     .inference_latency_ns = 0};
    for (std::uint16_t camera = 0; camera < 2; ++camera) {
        set.detections.push_back(
            {.camera = camera,
             .kind = DetectionClass::kPerson,
             .role = DetectionRole::kPlayer,
             .box = {static_cast<float>(kPlayerStartX + (pair_id * kPlayerStepX) % kPlayerTravelX),
                     static_cast<float>(kPlayerStartY + camera * kPlayerCameraOffsetY),
                     kPlayerWidth, kPlayerHeight},
             .confidence = 1.F});
        set.detections.push_back(
            {.camera = camera,
             .kind = DetectionClass::kBall,
             .role = DetectionRole::kUnknown,
             .box = {static_cast<float>(kBallStartX + (pair_id * kBallStepX) % kBallTravelX),
                     static_cast<float>(kBallStartY + camera * kBallCameraOffsetY), kBallSize,
                     kBallSize},
             .confidence = 1.F});
    }
    if (results_) {
        results_(std::move(set));
    }
    return true;
}

}  // namespace sst::vision

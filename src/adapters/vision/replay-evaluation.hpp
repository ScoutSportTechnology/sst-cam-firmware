#pragma once

#include <cstdint>
#include <filesystem>

#include "domain/vision/services/evaluation.hpp"
#include "vision/ports/camera-geometry.hpp"

namespace sst::vision {

struct ReplaySample {
    std::uint64_t pair_id{0};
    std::uint64_t timestamp_ns{0};
    std::uint64_t pose_timestamp_ns{0};
    VirtualCameraPose pose;
};

struct ReplayEvaluation {
    std::uint64_t frames{0};
    std::uint64_t output_frames{0};
    std::vector<ReplaySample> samples;
    PlayerMetrics players;
    PoseMetrics pose;
    std::uint64_t ball_observations{0};
};

[[nodiscard]] auto EvaluateReplay(
    const std::pair<std::filesystem::path, std::filesystem::path>& files,
    const ICameraGeometry& geometry) -> ReplayEvaluation;
[[nodiscard]] auto EvaluateReplay(
    const std::pair<std::filesystem::path, std::filesystem::path>& files) -> ReplayEvaluation;

}  // namespace sst::vision

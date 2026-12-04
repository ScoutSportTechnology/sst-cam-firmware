#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>

#include "app/vision/ports/detector.hpp"

namespace sst::vision {

class TensorRtDetector final : public IDetector {
   public:
    explicit TensorRtDetector(const std::string& engine_path);
    ~TensorRtDetector() override;
    TensorRtDetector(const TensorRtDetector&) = delete;
    auto operator=(const TensorRtDetector&) -> TensorRtDetector& = delete;

    auto Submit(std::uint64_t pair_id, const sst::pipeline::FramePair& pair) -> bool override;
    [[nodiscard]] auto Skipped() const -> std::uint64_t override { return 0; }
    auto SetResults(Results results) -> void override { results_ = std::move(results); }

    static auto Decode(std::uint64_t pair_id, std::uint64_t sensor_timestamp_ns, int width,
                       int height, std::span<const float> dets,
                       std::span<const float> labels) -> DetectionSet;

   private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    Results results_;
};

}  // namespace sst::vision

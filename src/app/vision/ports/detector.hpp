#pragma once

#include <cstdint>
#include <functional>
#include <utility>

#include "domain/pipeline/services/frame-pair-synchronizer.hpp"
#include "domain/vision/models/detection-set.hpp"

namespace sst::vision {

// Submit borrows the pair for the duration of the call; adapters must not retain its surfaces.
class IDetector {
   public:
    using Results = std::function<void(DetectionSet)>;
    virtual ~IDetector() = default;
    virtual auto Submit(std::uint64_t pair_id, const sst::pipeline::FramePair& pair) -> bool = 0;
    [[nodiscard]] virtual auto Skipped() const -> std::uint64_t = 0;
    virtual auto SetResults(Results results) -> void = 0;
};

}  // namespace sst::vision

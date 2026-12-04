#pragma once

#include <cstdint>
#include <utility>

#include "app/vision/ports/detector.hpp"

namespace sst::vision {

class SyntheticDetector final : public IDetector {
   public:
    auto Submit(std::uint64_t pair_id, const sst::pipeline::FramePair& pair) -> bool override;
    [[nodiscard]] auto Skipped() const -> std::uint64_t override { return 0; }
    auto SetResults(Results results) -> void override { results_ = std::move(results); }

   private:
    Results results_;
};

}  // namespace sst::vision

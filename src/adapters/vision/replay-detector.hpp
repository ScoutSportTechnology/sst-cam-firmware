#pragma once

#include <cstdint>
#include <istream>
#include <map>
#include <utility>

#include "app/vision/ports/detector.hpp"

namespace sst::vision {

class ReplayDetector final : public IDetector {
   public:
    explicit ReplayDetector(std::istream& input);
    auto Submit(std::uint64_t pair_id, const sst::pipeline::FramePair& pair) -> bool override;
    [[nodiscard]] auto Skipped() const -> std::uint64_t override { return skipped_; }
    [[nodiscard]] auto Empty() const -> bool { return sets_.empty(); }
    auto SetResults(Results results) -> void override { results_ = std::move(results); }

   private:
    std::map<std::uint64_t, DetectionSet> sets_;
    std::uint64_t skipped_{0};
    Results results_;
};

}  // namespace sst::vision

#pragma once

#include <cstdint>
#include <istream>
#include <map>
#include <optional>
#include <utility>

#include "adapters/vision/replay-split-geometry.hpp"
#include "app/vision/ports/detector.hpp"

namespace sst::vision {

class ReplayDetector final : public IDetector {
   public:
    explicit ReplayDetector(std::istream& input);
    auto Submit(std::uint64_t pair_id, const sst::pipeline::FramePair& pair) -> bool override;
    [[nodiscard]] auto Skipped() const -> std::uint64_t override { return skipped_; }
    [[nodiscard]] auto Empty() const -> bool { return sets_.empty(); }
    [[nodiscard]] auto SplitGeometry() const -> std::optional<ReplaySplitMetadata> {
        return geometry_;
    }
    auto SetResults(Results results) -> void override { results_ = std::move(results); }

   private:
    std::optional<ReplaySplitMetadata> geometry_;
    std::map<std::uint64_t, DetectionSet> sets_;
    std::uint64_t skipped_{0};
    Results results_;
};

}  // namespace sst::vision

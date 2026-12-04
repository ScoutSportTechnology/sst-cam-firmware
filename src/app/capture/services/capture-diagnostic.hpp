#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <ostream>

#include "adapters/capture/frame/argus/direct-capture.hpp"

namespace sst::capture {
struct MeterStats {
    bool stayed_in_band{true};
    std::uint64_t first_in_band_frame{0};
    double first_in_band_seconds{0};
    std::uint64_t median_failures{0};
    std::uint64_t total_frames{0};
    std::uint64_t in_band_frames{0};
    std::uint64_t longest_excursion_frames{0};
    double longest_excursion_ms{0};
    float min_sample{1};
    float max_sample{0};
};

class MeterEvaluator {
   public:
    explicit MeterEvaluator(float target_luma) : target_luma_(target_luma) {}
    auto Observe(const argus::Sample& combined_meter) -> void;
    [[nodiscard]] auto Stats() const -> MeterStats { return stats_; }

   private:
    float target_luma_;
    MeterStats stats_;
    std::deque<float> recent_;
    std::uint64_t first_timestamp_ns_{0};
    std::uint64_t excursion_start_ns_{0};
    std::uint64_t excursion_frames_{0};
};

// An operator-only capture check; never called by normal firmware startup.
auto RunCaptureDiagnostic(std::shared_ptr<argus::Hardware> hardware,
                          std::chrono::steady_clock::duration duration, std::ostream& output,
                          float target_luma = argus::kDefaultTargetLuma) -> int;
}  // namespace sst::capture

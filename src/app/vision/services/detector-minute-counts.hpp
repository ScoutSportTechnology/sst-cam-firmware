#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <vector>

namespace sst::vision {

// Counts detections by elapsed minute of the live diagnostic, not sensor PTS.
class DetectorMinuteCounts {
   public:
    auto Record(std::chrono::steady_clock::duration elapsed, std::size_t detections) -> void;
    auto Write(std::chrono::steady_clock::duration elapsed, std::ostream& output) const -> void;

   private:
    std::vector<std::uint64_t> counts_;
};

}  // namespace sst::vision

#include "app/vision/services/detector-minute-counts.hpp"

namespace sst::vision {
namespace {
constexpr auto kMinute = std::chrono::minutes(1);
}

auto DetectorMinuteCounts::Record(std::chrono::steady_clock::duration elapsed,
                                  std::size_t detections) -> void {
    const auto minute = elapsed / kMinute;
    if (minute < 0) {
        return;
    }
    const auto index = static_cast<std::size_t>(minute);
    if (counts_.size() <= index) {
        counts_.resize(index + 1);
    }
    counts_[index] += detections;
}

auto DetectorMinuteCounts::Write(std::chrono::steady_clock::duration elapsed,
                                 std::ostream& output) const -> void {
    const auto full_minutes = elapsed / kMinute;
    if (full_minutes < 0) {
        return;
    }
    const auto complete = static_cast<std::size_t>(full_minutes);
    const bool partial = elapsed % kMinute != std::chrono::steady_clock::duration::zero();
    for (std::size_t index = 0; index < complete + static_cast<std::size_t>(partial); ++index) {
        output << "detector_minute minute=" << index + 1
               << " detections=" << (index < counts_.size() ? counts_[index] : 0)
               << " partial=" << (index >= complete ? "true" : "false") << '\n';
    }
}

}  // namespace sst::vision

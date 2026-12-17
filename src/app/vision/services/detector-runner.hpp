#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

#include "app/vision/ports/detector.hpp"

namespace sst::vision {

// Called by the capture consumer; inference executes on its own worker, not on capture polling.
class DetectorRunner {
   public:
    DetectorRunner(IDetector& detector, bool deployment_gate,
                   std::function<void(std::uint64_t)> on_failure = {});
    ~DetectorRunner();
    DetectorRunner(const DetectorRunner&) = delete;
    auto operator=(const DetectorRunner&) -> DetectorRunner& = delete;
    auto Offer(std::uint64_t pair_id, const sst::pipeline::FramePair& pair,
               const std::function<void()>& on_accepted = {}) -> void;
    auto Reset() -> void;
    [[nodiscard]] auto Skipped() const -> std::uint64_t;

   private:
    IDetector& detector_;
    bool deployment_gate_;
    std::function<void(std::uint64_t)> on_failure_;
    std::optional<std::chrono::nanoseconds> last_submission_;
    std::uint64_t skipped_{0};
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    bool busy_{false};
    bool stopping_{false};
    std::optional<std::pair<std::uint64_t, sst::pipeline::FramePair>> pending_;
    std::thread worker_;
    auto Work() -> void;
};

}  // namespace sst::vision

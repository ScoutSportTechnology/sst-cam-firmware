#include "app/vision/services/detector-runner.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

namespace {
class CountingDetector : public sst::vision::IDetector {
   public:
    auto Submit(std::uint64_t pair_id, const sst::pipeline::FramePair& pair) -> bool override {
        std::lock_guard lock(mutex);
        ids.push_back(pair_id);
        timestamps.push_back(pair.pts.count());
        changed.notify_all();
        return true;
    }
    [[nodiscard]] auto Skipped() const -> std::uint64_t override { return 0; }
    auto SetResults(Results /*results*/) -> void override {}
    std::vector<std::uint64_t> ids;
    std::vector<std::int64_t> timestamps;
    std::mutex mutex;
    std::condition_variable changed;
};
}  // namespace

TEST(DetectorRunner, SamplesEveryOtherThirtyFpsPairAtFifteenHertz) {
    constexpr std::uint64_t kFrameCount = 30;
    constexpr std::uint64_t kFrameIntervalNs = 33333333;
    CountingDetector detector;
    sst::vision::DetectorRunner runner(detector, true);
    for (std::uint64_t pair_id = 0; pair_id < kFrameCount; ++pair_id) {
        sst::pipeline::FramePair pair;
        pair.pts = std::chrono::nanoseconds(pair_id * kFrameIntervalNs);
        runner.Offer(pair_id, pair);
    }
    std::unique_lock lock(detector.mutex);
    ASSERT_TRUE(detector.changed.wait_for(lock, std::chrono::seconds(2),
                                          [&] { return !detector.ids.empty(); }));
    EXPECT_EQ(detector.ids.front(), 0);
    EXPECT_LE(detector.ids.size(), 15);
    EXPECT_GE(runner.Skipped(), 15);
}

TEST(DetectorRunner, ThirtyFpsWithTwentyThreeMsWorkerProducesFifteenResults) {
    class TimedDetector final : public CountingDetector {
       public:
        auto Submit(std::uint64_t pair_id, const sst::pipeline::FramePair& pair) -> bool override {
            constexpr auto kWorkerLatency = std::chrono::milliseconds(23);
            std::this_thread::sleep_for(kWorkerLatency);
            return CountingDetector::Submit(pair_id, pair);
        }
    } detector;
    constexpr std::uint64_t kFrameCount = 90;
    constexpr auto kInterval = std::chrono::nanoseconds(33'333'333);
    constexpr auto kCadence = std::chrono::milliseconds(33);
    sst::vision::DetectorRunner runner(detector, true);
    auto due = std::chrono::steady_clock::now();
    for (std::uint64_t i = 0; i < kFrameCount; ++i) {
        sst::pipeline::FramePair pair;
        // The actual capture PTS jitters around 30 Hz; even two-frame gaps often fall
        // a little short of exactly 66,666,666 ns.
        pair.pts = i * kInterval - (i / 2) * std::chrono::microseconds(2);
        runner.Offer(i, pair);
        due += kCadence;
        std::this_thread::sleep_until(due);
    }
    std::unique_lock lock(detector.mutex);
    ASSERT_TRUE(detector.changed.wait_for(lock, std::chrono::seconds(2),
                                          [&] { return detector.ids.size() >= 43; }));
    EXPECT_GE(detector.ids.size(), 43);
    EXPECT_LE(detector.ids.size(), 47);
    EXPECT_LE(runner.Skipped(), 47);
}

TEST(DetectorRunner, GateOffNeverSubmitsOrRetainsPair) {
    CountingDetector detector;
    sst::vision::DetectorRunner runner(detector, false);
    sst::pipeline::FramePair pair;
    pair.pts = std::chrono::nanoseconds(1);
    runner.Offer(1, pair);
    {
        std::lock_guard lock(detector.mutex);
        EXPECT_TRUE(detector.ids.empty());
    }
    EXPECT_EQ(runner.Skipped(), 0);
}

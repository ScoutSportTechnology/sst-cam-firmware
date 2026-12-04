#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <vector>
#include <mutex>
#include <condition_variable>

#include "app/vision/services/detector-runner.hpp"

namespace {
class CountingDetector : public sst::vision::IDetector {
   public:
    auto Submit(std::uint64_t id, const sst::pipeline::FramePair& pair) -> bool override {
        std::lock_guard lock(mutex);
        ids.push_back(id);
        timestamps.push_back(pair.pts.count());
        changed.notify_all();
        return true;
    }
    auto Skipped() const -> std::uint64_t override { return 0; }
    auto SetResults(Results /*results*/) -> void override {}
    std::vector<std::uint64_t> ids;
    std::vector<std::int64_t> timestamps;
    std::mutex mutex;
    std::condition_variable changed;
};
}  // namespace

TEST(DetectorRunner, SamplesEveryOtherThirtyFpsPairAtFifteenHertz) {
    CountingDetector detector;
    sst::vision::DetectorRunner runner(detector, true);
    for (std::uint64_t id = 0; id < 30; ++id) {
        sst::pipeline::FramePair pair;
        pair.pts = std::chrono::nanoseconds(id * 33333333);
        runner.Offer(id, pair);
    }
    std::unique_lock lock(detector.mutex);
    ASSERT_TRUE(detector.changed.wait_for(lock, std::chrono::seconds(2),
                                          [&] { return !detector.ids.empty(); }));
    EXPECT_EQ(detector.ids.front(), 0);
    EXPECT_LE(detector.ids.size(), 15);
    EXPECT_GE(runner.Skipped(), 15);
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

#include <gtest/gtest.h>

#include "adapters/vision/rig-estimate-geometry.hpp"
#include "domain/vision/services/tracker.hpp"

namespace sst::vision {
namespace {

TEST(VisionTracker, KeepsPersonIdentityAcrossMissAndOverlap) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    auto first = tracker.Update({1, 1'000'000'000, "oracle", 0,
                                 {{0, DetectionClass::kPerson, DetectionRole::kPlayer,
                                   {3750, 900, 80, 160}, 0.95F},
                                  {1, DetectionClass::kPerson, DetectionRole::kPlayer,
                                   {90, 900, 80, 160}, 0.9F}}});
    ASSERT_EQ(first.persons.size(), 1);
    auto missed = tracker.Update({2, 1'066'666'667, "oracle", 0, {}});
    ASSERT_EQ(missed.persons.size(), 1);
    auto found = tracker.Update({3, 1'133'333'334, "oracle", 0,
                                 {{1, DetectionClass::kPerson, DetectionRole::kPlayer,
                                   {94, 902, 80, 160}, 0.92F}}});
    ASSERT_EQ(found.persons.size(), 1);
    EXPECT_EQ(found.persons.front().id, first.persons.front().id);
}

TEST(VisionTracker, ExtrapolatesBallAcrossMissButRejectsDistantFalsePositive) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    tracker.Update({1, 1'000'000'000, "oracle", 0,
                    {{0, DetectionClass::kBall, DetectionRole::kUnknown,
                      {1000, 1000, 20, 20}, 0.9F}}});
    auto moving = tracker.Update({2, 1'100'000'000, "oracle", 0,
                                  {{0, DetectionClass::kBall, DetectionRole::kUnknown,
                                    {1100, 1000, 20, 20}, 0.9F}}});
    ASSERT_TRUE(moving.ball);
    auto missed = tracker.Update({3, 1'200'000'000, "oracle", 0,
                                  {{0, DetectionClass::kBall, DetectionRole::kUnknown,
                                    {3500, 1600, 20, 20}, 0.3F}}});
    ASSERT_TRUE(missed.ball);
    EXPECT_NEAR(missed.ball->box.x, 1200, 35);
    EXPECT_EQ(missed.ball->id, moving.ball->id);
}

TEST(VisionTracker, IgnoresOutOfOrderBatches) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    tracker.Update({1, 1'000'000'000, "oracle", 0,
                    {{0, DetectionClass::kBall, DetectionRole::kUnknown,
                      {1000, 1000, 20, 20}, 0.9F}}});
    const auto stale = tracker.Update({0, 900'000'000, "oracle", 0,
                                       {{0, DetectionClass::kBall, DetectionRole::kUnknown,
                                         {3000, 1000, 20, 20}, 0.9F}}});
    ASSERT_TRUE(stale.ball);
    EXPECT_NEAR(stale.ball->box.x, 1000, 1);
}

}  // namespace
}  // namespace sst::vision

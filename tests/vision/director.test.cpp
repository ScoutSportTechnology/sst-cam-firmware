#include "domain/vision/services/director.hpp"

#include <gtest/gtest.h>

namespace sst::vision {
namespace {

// Synthetic timestamps and view positions are deliberate input fixtures.
// NOLINTBEGIN(readability-magic-numbers)

TEST(VisionDirector, EmptyAndStaleObservationsReturnSafeCenteredPose) {
    Director director;
    const auto center = director.Pose({}, 1'000'000'000);
    EXPECT_NEAR(center.center_x, 3750, 1);
    EXPECT_NEAR(center.center_y, 1080, 1);
    EXPECT_EQ(center.crop_width, 3840);
    TrackSet old{
        0, 1'000'000'000, {}, Track{1, DetectionClass::kBall, {6500, 900, 20, 20}, 0, 0, 1.0F}};
    const auto stale = director.Pose(old, 4'000'000'000);
    EXPECT_NEAR(stale.center_x, 3750, 1);
}

TEST(VisionDirector, BallGuidesSmoothBoundedPoseAtThirtyFramesPerSecond) {
    Director director;
    director.Pose({}, 1'000'000'000);
    TrackSet action{
        1, 1'000'000'000, {}, Track{1, DetectionClass::kBall, {7000, 1100, 20, 20}, 0, 0, 1.0F}};
    const auto first = director.Pose(action, 1'033'333'333);
    EXPECT_GT(first.center_x, 3750);
    EXPECT_LT(first.center_x, 3900);
    EXPECT_LE(first.center_x + first.crop_width / 2, 7500);
    const auto next = director.Pose(action, 1'066'666'666);
    EXPECT_LE(next.center_x - first.center_x, 150);
}

TEST(VisionDirector, AcceptsValidObservationAtTimestampZero) {
    Director director;
    TrackSet action{0, 0, {}, Track{1, DetectionClass::kBall, {6000, 1100, 20, 20}, 0, 0, 1.0F}};
    director.Pose(action, 0);
    const auto pose = director.Pose(action, 33'333'333);
    EXPECT_GT(pose.center_x, 3750);
}

TEST(VisionDirector, RefusesObservationsBeyondLookAhead) {
    Director director;
    TrackSet future{
        1, 3'000'000'000, {}, Track{1, DetectionClass::kBall, {7000, 1100, 20, 20}, 0, 0, 1.0F}};
    const auto pose = director.Pose(future, 1'000'000'000);
    EXPECT_NEAR(pose.center_x, 3750, 1);
}

// NOLINTEND(readability-magic-numbers)
}  // namespace
}  // namespace sst::vision

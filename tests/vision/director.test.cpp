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

TEST(VisionDirector, UnconfirmedBallDoesNotPullAwayFromPlayers) {
    Director director;
    director.Pose({}, 1'000'000'000);
    TrackSet action{1,
                    1'033'333'333,
                    {{2, DetectionClass::kPerson, {2500, 900, 100, 200}, 0, 0, 1.0F}},
                    Track{1, DetectionClass::kBall, {7000, 1900, 20, 20}, 0, 0, 1.0F}};
    const auto first = director.Pose(action, action.sensor_timestamp_ns);
    EXPECT_LT(first.center_x, 3750);
    action.sensor_timestamp_ns += 66'666'667;
    action.ball->confidence = 0.3F;
    const auto low_confidence = director.Pose(action, action.sensor_timestamp_ns);
    EXPECT_LT(low_confidence.center_x, first.center_x);
}

TEST(VisionDirector, PersistentStaticSpareBallAndGoalkeeperDoNotPullFromPlay) {
    Director director;
    director.Pose({}, 1'000'000'000);
    TrackSet action{1,
                    1'033'333'333,
                    {{2, DetectionClass::kPerson, {2500, 900, 100, 200}, 0, 0, 1.0F},
                     {3, DetectionClass::kPerson, {2600, 900, 100, 200}, 0, 0, 1.0F},
                     {4, DetectionClass::kPerson, {6920, 1700, 100, 200}, 0, 0, 1.0F}},
                    Track{1, DetectionClass::kBall, {7000, 1900, 20, 20}, 0, 0, 1.0F}};
    director.Pose(action, action.sensor_timestamp_ns);
    action.sensor_timestamp_ns += 66'666'667;
    const auto pose = director.Pose(action, action.sensor_timestamp_ns);
    EXPECT_LT(pose.center_x, 3750);
    EXPECT_EQ(pose.crop_width, 3840);
}

TEST(VisionDirector, OneBallDetectionThenMissBesideActivePlayersDoesNotGuideFraming) {
    Director director;
    director.Pose({}, 1'000'000'000);
    TrackSet observed{1,
                      1'033'333'333,
                      {{2, DetectionClass::kPerson, {2500, 900, 100, 200}, 300, 0, 1.0F}},
                      Track{1, DetectionClass::kBall, {6000, 1100, 20, 20}, 0, 0, 1.0F}};
    director.Pose(observed, observed.sensor_timestamp_ns);
    observed.sensor_timestamp_ns += 66'666'667;
    observed.ball->confidence = 0;  // tracker predicts position, not a new detection
    const auto pose = director.Pose(observed, observed.sensor_timestamp_ns);
    EXPECT_LT(pose.center_x, 3750);
    EXPECT_EQ(pose.crop_width, 3840);
}

TEST(VisionDirector, PersistentBallNearActivePlayersGuidesSmoothBoundedPose) {
    Director director;
    director.Pose({}, 1'000'000'000);
    TrackSet action{1,
                    1'033'333'333,
                    {{2, DetectionClass::kPerson, {5900, 1000, 100, 200}, 300, 0, 1.0F},
                     {3, DetectionClass::kPerson, {6100, 1000, 100, 200}, 300, 0, 1.0F}},
                    Track{1, DetectionClass::kBall, {6000, 1100, 20, 20}, 0, 0, 1.0F}};
    director.Pose(action, action.sensor_timestamp_ns);
    action.sensor_timestamp_ns += 66'666'667;
    const auto first = director.Pose(action, action.sensor_timestamp_ns);
    EXPECT_GT(first.center_x, 3750);
    EXPECT_LE(first.center_x - 3750, 300);
    EXPECT_LE(first.center_x + first.crop_width / 2, 7500);
    const auto next = director.Pose(action, action.sensor_timestamp_ns + 33'333'333);
    EXPECT_LE(next.center_x - first.center_x, 150);
}

TEST(VisionDirector, BallBesideSingleStationaryGoalkeeperUsesActivePlayerCluster) {
    Director director;
    director.Pose({}, 1'000'000'000);
    TrackSet action{1,
                    1'033'333'333,
                    {{2, DetectionClass::kPerson, {2500, 900, 100, 200}, 0, 0, 1.0F},
                     {3, DetectionClass::kPerson, {2600, 900, 100, 200}, 0, 0, 1.0F},
                     {4, DetectionClass::kPerson, {6000, 1000, 100, 200}, 0, 0, 1.0F}},
                    Track{1, DetectionClass::kBall, {6000, 1100, 20, 20}, 0, 0, 1.0F}};
    director.Pose(action, action.sensor_timestamp_ns);
    action.sensor_timestamp_ns += 66'666'667;
    const auto pose = director.Pose(action, action.sensor_timestamp_ns);
    EXPECT_LT(pose.center_x, 3750);
    EXPECT_EQ(pose.crop_width, 3840);
}

TEST(VisionDirector, PersistentBallBesideMovingPlayerGuidesFraming) {
    Director director;
    director.Pose({}, 1'000'000'000);
    TrackSet action{1,
                    1'033'333'333,
                    {{2, DetectionClass::kPerson, {6000, 1000, 100, 200}, 300, 0, 1.0F}},
                    Track{1, DetectionClass::kBall, {6000, 1100, 20, 20}, 0, 0, 1.0F}};
    director.Pose(action, action.sensor_timestamp_ns);
    action.sensor_timestamp_ns += 66'666'667;
    const auto pose = director.Pose(action, action.sensor_timestamp_ns);
    EXPECT_GT(pose.center_x, 3750);
    EXPECT_LT(pose.crop_width, 3840);
}

TEST(VisionDirector, PersistentMovingBallGuidesEvenWithoutNearbyPlayers) {
    Director director;
    director.Pose({}, 1'000'000'000);
    TrackSet action{1,
                    1'033'333'333,
                    {{2, DetectionClass::kPerson, {2500, 900, 100, 200}, 0, 0, 1.0F}},
                    Track{1, DetectionClass::kBall, {6000, 1100, 20, 20}, 600, 0, 1.0F}};
    director.Pose(action, action.sensor_timestamp_ns);
    action.sensor_timestamp_ns += 66'666'667;
    action.ball->box.x += 40;
    const auto pose = director.Pose(action, action.sensor_timestamp_ns);
    EXPECT_GT(pose.center_x, 3750);
    EXPECT_LT(pose.crop_width, 3840);
}

TEST(VisionDirector, BallFramingFavorsPlayersOverTouchlineForeground) {
    Director director;
    director.Pose({}, 1'000'000'000);
    TrackSet action{1,
                    1'033'333'333,
                    {{2, DetectionClass::kPerson, {4000, 900, 100, 200}, 0, 0, 1.0F}},
                    Track{1, DetectionClass::kBall, {4000, 1840, 20, 20}, 450, 0, 1.0F}};
    director.Pose(action, action.sensor_timestamp_ns);
    VirtualCameraPose pose;
    for (int frame = 0; frame < 90; ++frame) {
        action.sensor_timestamp_ns += 33'333'333;
        action.ball->box.x += 15;
        pose = director.Pose(action, action.sensor_timestamp_ns);
    }
    EXPECT_LT(pose.crop_width, 3000);
    EXPECT_GT(pose.center_y, 1080);
    EXPECT_LT(pose.center_y, 1350);
    EXPECT_GE(pose.center_y - pose.crop_width * 1080 / 1920 / 2, 0);
}

TEST(VisionDirector, AcceptsValidObservationAtTimestampZero) {
    Director director;
    TrackSet action{0,
                    0,
                    {{2, DetectionClass::kPerson, {5900, 1000, 100, 200}, 300, 0, 1.0F},
                     {3, DetectionClass::kPerson, {6100, 1000, 100, 200}, 300, 0, 1.0F}},
                    Track{1, DetectionClass::kBall, {6000, 1100, 20, 20}, 0, 0, 1.0F}};
    director.Pose(action, 0);
    action.sensor_timestamp_ns = 33'333'333;
    const auto pose = director.Pose(action, action.sensor_timestamp_ns);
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

#include "domain/vision/services/tracker.hpp"

#include "domain/vision/services/evaluation.hpp"

#include <gtest/gtest.h>

#include "adapters/vision/rig-estimate-geometry.hpp"

namespace sst::vision {
namespace {

// Synthetic timestamps, boxes, and scores are deliberate input fixtures.
// NOLINTBEGIN(readability-magic-numbers)

TEST(VisionTracker, OneMissAndJitteredSeamViewsPreserveThreePlayerIds) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "noisy",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1000, 900, 50, 120}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3700, 900, 50, 120}, 0.85F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {54, 902, 50, 120}, 0.75F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {1000, 900, 50, 120}, 0.9F}}});
    ASSERT_EQ(first.persons.size(), 3);
    PlayerMetrics metrics;
    const std::vector<GroundTruthPerson> truth{{1, {1000, 900, 50, 120}},
                                                {2, {3700, 900, 50, 120}},
                                                {3, {4660, 900, 50, 120}}};
    metrics.Observe(truth, first.persons);
    const auto missed = tracker.Update(
        {2,
         1'066'666'667,
         "noisy",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1004, 901, 50, 120}, 0.9F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {1044, 903, 50, 120}, 0.9F}}});
    metrics.Observe(truth, missed.persons);
    const auto recovered = tracker.Update(
        {3,
         1'133'333'334,
         "noisy",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1010, 900, 50, 120}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3716, 900, 50, 120}, 0.75F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {42, 899, 50, 120}, 0.85F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {1080, 902, 50, 120}, 0.9F}}});
    ASSERT_EQ(recovered.persons.size(), 3);
    metrics.Observe(truth, recovered.persons);
    EXPECT_EQ(recovered.persons[1].id, first.persons[1].id);
    EXPECT_EQ(metrics.id_switches(), 0);
}

TEST(VisionTracker, KeepsPersonIdentityAcrossMissAndOverlap) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3750, 900, 80, 160}, 0.95F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {90, 900, 80, 160}, 0.9F}}});
    ASSERT_EQ(first.persons.size(), 1);
    auto missed = tracker.Update({2, 1'066'666'667, "oracle", 0, {}});
    ASSERT_EQ(missed.persons.size(), 1);
    auto found = tracker.Update(
        {3,
         1'133'333'334,
         "oracle",
         0,
         {{1, DetectionClass::kPerson, DetectionRole::kPlayer, {94, 902, 80, 160}, 0.92F}}});
    ASSERT_EQ(found.persons.size(), 1);
    EXPECT_EQ(found.persons.front().id, first.persons.front().id);
}

TEST(VisionTracker, ExtrapolatesBallAcrossMissButRejectsDistantFalsePositive) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kBall, DetectionRole::kUnknown, {1000, 1000, 20, 20}, 0.9F}}});
    auto moving = tracker.Update(
        {2,
         1'100'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kBall, DetectionRole::kUnknown, {1100, 1000, 20, 20}, 0.9F}}});
    if (!moving.ball) {
        FAIL() << "Initial ball track was not created";
        return;
    }
    auto missed = tracker.Update(
        {3,
         1'200'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kBall, DetectionRole::kUnknown, {3500, 1600, 20, 20}, 0.3F}}});
    if (!missed.ball) {
        FAIL() << "Missed ball was not extrapolated";
        return;
    }
    EXPECT_NEAR(missed.ball->box.x, 1200, 35);
    EXPECT_EQ(missed.ball->id, moving.ball->id);
}

TEST(VisionTracker, EmitsZeroConfidenceForPredictedBallUntilObservedAgain) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kBall, DetectionRole::kUnknown, {1000, 900, 20, 20}, 0.9F}}});
    if (!first.ball) {
        FAIL() << "Initial ball track missing";
        return;
    }
    EXPECT_FLOAT_EQ(first.ball->confidence, 0.9F);

    const auto predicted = tracker.Update({2, 1'100'000'000, "oracle", 0, {}});
    if (!predicted.ball) {
        FAIL() << "Ball track lost after missed observation";
        return;
    }
    EXPECT_EQ(predicted.ball->id, first.ball->id);
    EXPECT_FLOAT_EQ(predicted.ball->confidence, 0.0F);

    const auto observed = tracker.Update(
        {3,
         1'200'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kBall, DetectionRole::kUnknown, {1010, 900, 20, 20}, 0.8F}}});
    if (!observed.ball) {
        FAIL() << "Ball track was not recovered";
        return;
    }
    EXPECT_EQ(observed.ball->id, first.ball->id);
    EXPECT_FLOAT_EQ(observed.ball->confidence, 0.8F);
}

TEST(VisionTracker, IgnoresOutOfOrderBatches) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kBall, DetectionRole::kUnknown, {1000, 1000, 20, 20}, 0.9F}}});
    const auto stale = tracker.Update(
        {0,
         900'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kBall, DetectionRole::kUnknown, {3000, 1000, 20, 20}, 0.9F}}});
    if (!stale.ball) {
        FAIL() << "Out-of-order batch discarded the ball track";
        return;
    }
    EXPECT_NEAR(stale.ball->box.x, 1000, 1);
}

TEST(VisionTracker, ExpiresPersonBeforeMatchingAfterLongGap) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1000, 900, 60, 140}, 0.9F}}});
    ASSERT_EQ(first.persons.size(), 1);
    const auto after_gap = tracker.Update(
        {2,
         3'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1000, 900, 60, 140}, 0.9F}}});
    ASSERT_EQ(after_gap.persons.size(), 1);
    EXPECT_NE(after_gap.persons.front().id, first.persons.front().id);
}

TEST(VisionTracker, RecoversBallVelocityAfterMissingObservation) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kBall, DetectionRole::kUnknown, {1000, 900, 20, 20}, 0.9F}}});
    tracker.Update(
        {2,
         1'100'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kBall, DetectionRole::kUnknown, {1100, 900, 20, 20}, 0.9F}}});
    tracker.Update({3, 1'200'000'000, "oracle", 0, {}});
    const auto recovered = tracker.Update(
        {4,
         1'300'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kBall, DetectionRole::kUnknown, {1300, 900, 20, 20}, 0.9F}}});
    if (!recovered.ball) {
        FAIL() << "Ball track lost across one missed observation";
        return;
    }
    EXPECT_NEAR(recovered.ball->vx, 1000, 5);
    const auto predicted = tracker.Update({5, 1'400'000'000, "oracle", 0, {}});
    if (!predicted.ball) {
        FAIL() << "Recovered ball track was not extrapolated";
        return;
    }
    EXPECT_NEAR(predicted.ball->box.x, 1400, 5);
}

TEST(VisionTracker, RejectsImplausibleBallJumpOverShortInterval) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kBall, DetectionRole::kUnknown, {1000, 900, 20, 20}, 0.9F}}});
    if (!first.ball) {
        FAIL() << "Initial ball track missing";
        return;
    }
    const auto initial_id = first.ball->id;
    const auto jump = tracker.Update(
        {2,
         1'001'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kBall, DetectionRole::kUnknown, {1200, 900, 20, 20}, 0.9F}}});
    if (!jump.ball) {
        FAIL() << "Prior ball track should survive a spurious jump";
        return;
    }
    EXPECT_LT(jump.ball->vx, 3000);
    EXPECT_EQ(jump.ball->id, initial_id);
}

TEST(VisionTracker, DoesNotSpawnSecondIdForSameCameraDuplicate) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1000, 900, 60, 140}, 0.9F}}});
    ASSERT_EQ(first.persons.size(), 1);
    const auto duplicates = tracker.Update(
        {2,
         1'100'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1005, 902, 60, 140}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1010, 903, 60, 140}, 0.8F}}});
    ASSERT_EQ(duplicates.persons.size(), 1);
    EXPECT_EQ(duplicates.persons.front().id, first.persons.front().id);
}

TEST(VisionTracker, SpawnsTwoCloseDistinctPlayersOnFirstObservation) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1000, 900, 100, 100}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1040, 900, 100, 100}, 0.8F}}});
    ASSERT_EQ(first.persons.size(), 2);
    EXPECT_NE(first.persons[0].id, first.persons[1].id);
    EXPECT_NEAR(first.persons[0].box.x, 1000, 1);
    EXPECT_NEAR(first.persons[1].box.x, 1040, 1);
}

TEST(VisionTracker, MatchesAllPlayersBeforeAssigningAmbiguousDetection) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1000, 900, 30, 100}, 1.0F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1100, 900, 30, 100}, 1.0F}}});
    ASSERT_EQ(first.persons.size(), 2);
    const auto next = tracker.Update(
        {2,
         1'066'666'667,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1060, 900, 30, 100}, 1.0F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1110, 900, 30, 100}, 1.0F}}});
    ASSERT_EQ(next.persons.size(), 2);
    EXPECT_EQ(next.persons[0].id, first.persons[0].id);
    EXPECT_NEAR(next.persons[0].box.x, 1060, 1);
    EXPECT_EQ(next.persons[1].id, first.persons[1].id);
    EXPECT_NEAR(next.persons[1].box.x, 1110, 1);
}

TEST(VisionTracker, RetainsTwoIdsThroughCrossingWithReversedDetectionOrder) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1000, 900, 40, 100}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1200, 900, 40, 100}, 0.9F}}});
    ASSERT_EQ(first.persons.size(), 2);
    const auto left_id = first.persons[0].id;
    const auto right_id = first.persons[1].id;
    tracker.Update(
        {2,
         1'100'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1050, 900, 40, 100}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1130, 900, 40, 100}, 0.9F}}});
    const auto crossed = tracker.Update(
        {3,
         1'200'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1080, 900, 40, 100}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1120, 900, 40, 100}, 0.9F}}});
    ASSERT_EQ(crossed.persons.size(), 2);
    EXPECT_EQ(crossed.persons[0].id, left_id);
    EXPECT_EQ(crossed.persons[1].id, right_id);
    EXPECT_NEAR(crossed.persons[0].box.x, 1120, 1);
    EXPECT_NEAR(crossed.persons[1].box.x, 1080, 1);
}

// NOLINTEND(readability-magic-numbers)
}  // namespace
}  // namespace sst::vision

#include "domain/vision/services/tracker.hpp"

#include <gtest/gtest.h>

#include <cmath>

#include "adapters/vision/replay-split-geometry.hpp"
#include "adapters/vision/rig-estimate-geometry.hpp"
#include "domain/vision/services/evaluation.hpp"

namespace sst::vision {
namespace {

// Synthetic timestamps, boxes, and scores are deliberate input fixtures.
// NOLINTBEGIN(readability-magic-numbers)

TEST(VisionTracker, DistantZeroOverlapPersonDoesNotStealExistingId) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1000, 900, 50, 120}, 0.9F}}});
    ASSERT_EQ(first.persons.size(), 1);
    const auto next = tracker.Update(
        {2,
         1'066'666'667,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1080, 900, 50, 120}, 0.9F}}});
    ASSERT_EQ(next.persons.size(), 1);
    EXPECT_EQ(next.persons.front().id, first.persons.front().id);
    EXPECT_LT(next.persons.front().box.x, 1040);
    const auto restored = tracker.Update(
        {3,
         1'133'333'334,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1005, 900, 50, 120}, 0.9F}}});
    ASSERT_EQ(restored.persons.size(), 1);
    EXPECT_EQ(restored.persons.front().id, first.persons.front().id);
}

TEST(VisionTracker, LowConfidenceDetectionRestoresConfirmedIdWithoutNewBirth) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    tracker.Update(
        {1,
         1'000'000'000,
         "noisy",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1000, 900, 50, 120}, 0.9F}}});
    const auto confirmed = tracker.Update(
        {2,
         1'066'666'667,
         "noisy",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1005, 900, 50, 120}, 0.9F}}});
    ASSERT_EQ(confirmed.persons.size(), 1);
    const auto low = tracker.Update(
        {3,
         1'133'333'334,
         "noisy",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1010, 900, 50, 120}, 0.3F},
          {0, DetectionClass::kPerson, DetectionRole::kUnknown, {3000, 900, 50, 120}, 0.3F}}});
    ASSERT_EQ(low.persons.size(), 1);
    EXPECT_EQ(low.persons.front().id, confirmed.persons.front().id);
    EXPECT_NEAR(low.persons.front().box.x, 1010, 4);
    EXPECT_EQ(tracker.Update({4, 1'200'000'000, "noisy", 0, {}}).persons.size(), 1);
}

TEST(VisionTracker, RecoversLostPersonBeforeOneSecondButExpiresAfter) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1000, 900, 60, 140}, 0.9F}}});
    const auto confirmed = tracker.Update(
        {2,
         1'066'666'667,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1005, 900, 60, 140}, 0.9F}}});
    ASSERT_EQ(confirmed.persons.size(), 1);
    const auto lost = tracker.Update({3, 1'666'666'667, "oracle", 0, {}});
    EXPECT_TRUE(lost.persons.empty());
    const auto recovered = tracker.Update(
        {4,
         1'800'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1010, 900, 60, 140}, 0.9F}}});
    ASSERT_EQ(recovered.persons.size(), 1);
    EXPECT_EQ(recovered.persons.front().id, confirmed.persons.front().id);
    tracker.Update({5, 3'000'000'000, "oracle", 0, {}});
    const auto expired = tracker.Update(
        {6,
         3'066'666'667,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1010, 900, 60, 140}, 0.9F}}});
    EXPECT_TRUE(expired.persons.empty());
    const auto new_person = tracker.Update(
        {7,
         3'133'333'334,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1010, 900, 60, 140}, 0.9F}}});
    ASSERT_EQ(new_person.persons.size(), 1);
    EXPECT_NE(new_person.persons.front().id, confirmed.persons.front().id);
}

TEST(VisionTracker, KnownPlayerAndRefereeCrossWithoutSwappingIds) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1000, 900, 80, 100}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kReferee, {1060, 900, 80, 100}, 0.9F}}});
    ASSERT_EQ(first.persons.size(), 2);
    const auto crossed = tracker.Update(
        {2,
         1'066'666'667,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kReferee, {1000, 900, 80, 100}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1060, 900, 80, 100}, 0.9F}}});
    ASSERT_EQ(crossed.persons.size(), 2);
    EXPECT_EQ(crossed.persons[0].id, first.persons[0].id);
    EXPECT_EQ(crossed.persons[1].id, first.persons[1].id);
    EXPECT_GT(crossed.persons[0].box.x, crossed.persons[1].box.x);
}

TEST(VisionTracker, KeepsThreePlayerIdsThroughOneMiss) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {800, 900, 60, 140}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1200, 900, 60, 140}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1600, 900, 60, 140}, 0.9F}}});
    ASSERT_EQ(first.persons.size(), 3);
    const auto missed = tracker.Update(
        {2,
         1'066'666'667,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {805, 900, 60, 140}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1605, 900, 60, 140}, 0.9F}}});
    ASSERT_EQ(missed.persons.size(), 3);
    const auto recovered = tracker.Update(
        {3,
         1'133'333'334,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {810, 900, 60, 140}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1210, 900, 60, 140}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1610, 900, 60, 140}, 0.9F}}});
    ASSERT_EQ(recovered.persons.size(), 3);
    for (std::size_t index = 0; index < 3; ++index) {
        EXPECT_EQ(recovered.persons[index].id, first.persons[index].id);
    }
}

TEST(VisionTracker, PlayerMetricsKeepsAllThreeMatchedAcrossSingleMiss) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    PlayerMetrics metrics;
    const auto observe = [&](std::uint64_t pair, std::uint64_t time,
                             std::vector<Detection> detections,
                             const std::vector<GroundTruthPerson>& truth) {
        const auto tracks = tracker.Update({pair, time, "oracle", 0, std::move(detections)});
        metrics.Observe(truth, tracks.persons);
    };
    observe(1, 1'000'000'000,
            {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {800, 900, 60, 140}, 0.9F},
             {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1200, 900, 60, 140}, 0.9F},
             {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1600, 900, 60, 140}, 0.9F}},
            {{1, {800, 900, 60, 140}}, {2, {1200, 900, 60, 140}}, {3, {1600, 900, 60, 140}}});
    observe(2, 1'066'666'667,
            {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {805, 900, 60, 140}, 0.9F},
             {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1605, 900, 60, 140}, 0.9F}},
            {{1, {805, 900, 60, 140}}, {2, {1205, 900, 60, 140}}, {3, {1605, 900, 60, 140}}});
    observe(3, 1'133'333'334,
            {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {810, 900, 60, 140}, 0.9F},
             {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1210, 900, 60, 140}, 0.9F},
             {0, DetectionClass::kPerson, DetectionRole::kPlayer, {1610, 900, 60, 140}, 0.9F}},
            {{1, {810, 900, 60, 140}}, {2, {1210, 900, 60, 140}}, {3, {1610, 900, 60, 140}}});
    EXPECT_EQ(metrics.matched_instances(), 9);
    EXPECT_EQ(metrics.id_switches(), 0);
}

TEST(VisionTracker, NewPersonAfterInactivityNeedsTwoObservations) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1000, 900, 60, 140}, 0.9F}}});
    tracker.Update({2, 3'000'000'000, "oracle", 0, {}});
    const auto false_birth = tracker.Update(
        {3,
         3'066'666'667,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1800, 900, 60, 140}, 0.9F}}});
    EXPECT_TRUE(false_birth.persons.empty());
    const auto confirmed = tracker.Update(
        {4,
         3'133'333'334,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1805, 900, 60, 140}, 0.9F}}});
    ASSERT_EQ(confirmed.persons.size(), 1);
}

TEST(VisionTracker, OneFrameFalsePositiveDoesNotBecomeAVisibleTrack) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    tracker.Update({1, 1'000'000'000, "oracle", 0, {}});
    const auto candidate = tracker.Update(
        {2,
         1'066'666'667,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1000, 900, 60, 140}, 0.9F}}});
    EXPECT_TRUE(candidate.persons.empty());
    EXPECT_TRUE(tracker.Update({3, 1'133'333'334, "oracle", 0, {}}).persons.empty());
    const auto confirmed = tracker.Update(
        {4,
         1'200'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1005, 900, 60, 140}, 0.9F}}});
    EXPECT_TRUE(confirmed.persons.empty());
    const auto fresh = tracker.Update(
        {5,
         1'266'666'667,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1010, 900, 60, 140}, 0.9F}}});
    ASSERT_EQ(fresh.persons.size(), 1);
}

TEST(VisionTracker, PredictsFiniteBoundedPersonAfterIrregularAndStaleTimestamps) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3650, 900, 60, 140}, 0.9F}}});
    const auto moving = tracker.Update(
        {2,
         1'010'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3750, 900, 60, 140}, 0.9F}}});
    ASSERT_EQ(moving.persons.size(), 1);
    const auto stale = tracker.Update({0, 1'005'000'000, "oracle", 0, {}});
    EXPECT_FLOAT_EQ(stale.persons[0].box.x, moving.persons[0].box.x);
    const auto missed = tracker.Update({3, 1'300'000'000, "oracle", 0, {}});
    ASSERT_EQ(missed.persons.size(), 1);
    const auto& person = missed.persons[0];
    EXPECT_EQ(person.id, moving.persons[0].id);
    EXPECT_TRUE(std::isfinite(person.box.x));
    EXPECT_LE(person.box.x + person.box.w, 7500);
    EXPECT_GE(person.box.x, 0);
    EXPECT_LT(std::abs(person.vx), 3000);
}

TEST(VisionTracker, FirstBatchCloseSeamPeopleWithoutIdentityEvidenceRemainDistinct) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3750, 900, 80, 160}, 0.9F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {96, 900, 80, 160}, 0.9F}}});
    ASSERT_EQ(first.persons.size(), 2);
    EXPECT_NE(first.persons[0].id, first.persons[1].id);
}

TEST(VisionTracker, RepeatedExactSeamViewsWithoutIdentityEvidenceRemainDistinct) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto pair = [](std::uint64_t pair_id, std::uint64_t time) {
        return DetectionSet{
            pair_id,
            time,
            "oracle",
            0,
            {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3720, 900, 60, 140}, 0.9F},
             {1, DetectionClass::kPerson, DetectionRole::kPlayer, {60, 900, 60, 140}, 0.9F}}};
    };
    const auto first = tracker.Update(pair(1, 1'000'000'000));
    ASSERT_EQ(first.persons.size(), 2);
    const auto second = tracker.Update(pair(2, 1'066'666'667));
    ASSERT_EQ(second.persons.size(), 2);
    EXPECT_EQ(second.persons[0].id, first.persons[0].id);
    EXPECT_EQ(second.persons[1].id, first.persons[1].id);
}

TEST(VisionTracker, CompetingCrossCameraCandidatesRemainDistinct) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3730, 900, 80, 160}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3760, 900, 80, 160}, 0.9F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {85, 900, 80, 160}, 0.9F}}});
    ASSERT_EQ(first.persons.size(), 3);
    const auto second = tracker.Update(
        {2,
         1'066'666'667,
         "oracle",
         0,
         {{1, DetectionClass::kPerson, DetectionRole::kPlayer, {85, 900, 80, 160}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3760, 900, 80, 160}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3730, 900, 80, 160}, 0.9F}}});
    ASSERT_EQ(second.persons.size(), 3);
    for (std::size_t index = 0; index < 3; ++index) {
        EXPECT_EQ(second.persons[index].id, first.persons[index].id);
    }
}

TEST(VisionTracker, RepeatedCloseSeamPlayersRemainDistinct) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    for (std::uint64_t id = 1; id <= 4; ++id) {
        const auto tracks = tracker.Update(
            {id,
             1'000'000'000 + (id - 1) * 66'666'667,
             "oracle",
             0,
             {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3750, 900, 80, 160}, 0.9F},
              {1, DetectionClass::kPerson, DetectionRole::kPlayer, {96, 900, 80, 160}, 0.9F}}});
        ASSERT_EQ(tracks.persons.size(), 2);
    }
}

TEST(VisionTracker, ReplaySplitThreePlayersKeepIdsAcrossSeamMiss) {
    ReplaySplitGeometry geometry({7500, 2160, 4, {{{3840, 2160, 0, 0}, {3840, 2160, 3660, 0}}}});
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3500, 900, 50, 120}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3700, 900, 50, 120}, 0.9F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {300, 900, 50, 120}, 0.9F}}});
    ASSERT_EQ(first.persons.size(), 3);
    const auto second = tracker.Update(
        {2,
         1'066'666'667,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3502, 900, 50, 120}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3702, 900, 50, 120}, 0.8F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {44, 900, 50, 120}, 0.9F}}});
    ASSERT_EQ(second.persons.size(), 3);
    const auto missed = tracker.Update(
        {3,
         1'133'333'334,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3504, 900, 50, 120}, 0.9F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {46, 900, 50, 120}, 0.9F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {304, 900, 50, 120}, 0.9F}}});
    ASSERT_EQ(missed.persons.size(), 3);
    for (std::size_t index = 0; index < 3; ++index) {
        EXPECT_EQ(missed.persons[index].id, first.persons[index].id);
    }
}

TEST(VisionTracker, ReplaySplitSeamCrossingBothDirectionsKeepsId) {
    ReplaySplitGeometry geometry({7500, 2160, 4, {{{3840, 2160, 0, 0}, {3840, 2160, 3660, 0}}}});
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3700, 900, 60, 140}, 0.9F}}});
    ASSERT_EQ(first.persons.size(), 1);
    const auto right = tracker.Update(
        {2,
         1'066'666'667,
         "oracle",
         0,
         {{1, DetectionClass::kPerson, DetectionRole::kPlayer, {47, 900, 60, 140}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3705, 900, 60, 140}, 0.8F}}});
    ASSERT_EQ(right.persons.size(), 1);
    EXPECT_EQ(right.persons.front().id, first.persons.front().id);
    const auto back = tracker.Update(
        {3,
         1'133'333'334,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3710, 900, 60, 140}, 0.9F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {52, 900, 60, 140}, 0.8F}}});
    ASSERT_EQ(back.persons.size(), 1);
    EXPECT_EQ(back.persons.front().id, first.persons.front().id);
}

TEST(VisionTracker, ExactSeamPersonAbstentionDoesNotAlterBall) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto update = [&](std::uint64_t pair_id, std::uint64_t time, float ball_x) {
        return tracker.Update(
            {pair_id,
             time,
             "oracle",
             0,
             {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3720, 900, 60, 140}, 0.9F},
              {1, DetectionClass::kPerson, DetectionRole::kPlayer, {60, 900, 60, 140}, 0.9F},
              {0, DetectionClass::kBall, DetectionRole::kUnknown, {ball_x, 1000, 20, 20}, 0.9F}}});
    };
    const auto first = update(1, 1'000'000'000, 1000);
    if (!first.ball) {
        FAIL() << "Initial ball track missing";
        return;
    }
    const auto second = update(2, 1'066'666'667, 1005);
    if (!second.ball) {
        FAIL() << "Ball track lost during seam observation";
        return;
    }
    ASSERT_EQ(second.persons.size(), 2);
    EXPECT_EQ(second.ball->id, first.ball->id);
    EXPECT_NEAR(second.ball->box.x, 1005, 1);
    EXPECT_FLOAT_EQ(second.ball->confidence, 0.9F);
}

TEST(VisionTracker, JitteredSeamPairKeepsOneIdentityAcrossSingleMiss) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3750, 900, 80, 160}, 0.8F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {97, 902, 78, 158}, 0.9F}}});
    ASSERT_EQ(first.persons.size(), 2);
    const auto missed = tracker.Update({2, 1'066'666'667, "oracle", 0, {}});
    ASSERT_EQ(missed.persons.size(), 2);
    const auto recovered = tracker.Update(
        {3,
         1'133'333'334,
         "oracle",
         0,
         {{1, DetectionClass::kPerson, DetectionRole::kPlayer, {101, 901, 79, 159}, 0.8F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3754, 900, 80, 160}, 0.95F}}});
    ASSERT_EQ(recovered.persons.size(), 2);
    EXPECT_EQ(recovered.persons.front().id, first.persons.front().id);
    EXPECT_EQ(recovered.persons.back().id, first.persons.back().id);
}

TEST(VisionTracker, CloseCrossCameraPlayersKeepBothConfirmedIdentities) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3750, 900, 80, 160}, 0.9F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {115, 900, 80, 160}, 0.85F}}});
    ASSERT_EQ(first.persons.size(), 2);
    const auto second = tracker.Update(
        {2,
         1'066'666'667,
         "oracle",
         0,
         {{1, DetectionClass::kPerson, DetectionRole::kPlayer, {118, 900, 80, 160}, 0.92F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3753, 900, 80, 160}, 0.8F}}});
    ASSERT_EQ(second.persons.size(), 2);
    EXPECT_EQ(second.persons[0].id, first.persons[0].id);
    EXPECT_EQ(second.persons[1].id, first.persons[1].id);
}

TEST(VisionTracker, PredictedDistinctPlayersPreventCrossCameraFalseMerge) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         1'000'000'000,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3730, 900, 80, 160}, 0.9F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {130, 900, 80, 160}, 0.9F}}});
    ASSERT_EQ(first.persons.size(), 2);
    const auto second = tracker.Update(
        {2,
         1'066'666'667,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3750, 900, 80, 160}, 0.9F},
          {1, DetectionClass::kPerson, DetectionRole::kPlayer, {110, 900, 80, 160}, 0.9F}}});
    ASSERT_EQ(second.persons.size(), 2);
    const auto crossing = tracker.Update(
        {3,
         1'133'333'334,
         "oracle",
         0,
         {{1, DetectionClass::kPerson, DetectionRole::kPlayer, {98, 900, 80, 160}, 0.9F},
          {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3762, 900, 80, 160}, 0.9F}}});
    ASSERT_EQ(crossing.persons.size(), 2);
    EXPECT_EQ(crossing.persons[0].id, first.persons[0].id);
    EXPECT_EQ(crossing.persons[1].id, first.persons[1].id);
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
    ASSERT_EQ(first.persons.size(), 2);
    auto missed = tracker.Update({2, 1'066'666'667, "oracle", 0, {}});
    ASSERT_EQ(missed.persons.size(), 2);
    auto found = tracker.Update(
        {3,
         1'133'333'334,
         "oracle",
         0,
         {{1, DetectionClass::kPerson, DetectionRole::kPlayer, {94, 902, 80, 160}, 0.92F}}});
    ASSERT_EQ(found.persons.size(), 2);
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

TEST(VisionTracker, RepeatedZeroTimestampDoesNotReplayBatch) {
    RigEstimateGeometry geometry;
    Tracker tracker(geometry);
    const auto first = tracker.Update(
        {1,
         0,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1000, 900, 60, 140}, 0.9F}}});
    ASSERT_EQ(first.persons.size(), 1);
    const auto duplicate = tracker.Update(
        {2,
         0,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {2000, 900, 60, 140}, 0.9F}}});
    ASSERT_EQ(duplicate.persons.size(), 1);
    EXPECT_EQ(duplicate.pair_id, first.pair_id);
    EXPECT_EQ(duplicate.persons.front().id, first.persons.front().id);
    EXPECT_FLOAT_EQ(duplicate.persons.front().box.x, first.persons.front().box.x);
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
    EXPECT_TRUE(after_gap.persons.empty());
    const auto confirmed = tracker.Update(
        {3,
         3'066'666'667,
         "oracle",
         0,
         {{0, DetectionClass::kPerson, DetectionRole::kPlayer, {1000, 900, 60, 140}, 0.9F}}});
    ASSERT_EQ(confirmed.persons.size(), 1);
    EXPECT_NE(confirmed.persons.front().id, first.persons.front().id);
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
    EXPECT_NEAR(crossed.persons[0].box.x, 1120, 4);
    EXPECT_NEAR(crossed.persons[1].box.x, 1080, 4);
}

// NOLINTEND(readability-magic-numbers)
}  // namespace
}  // namespace sst::vision

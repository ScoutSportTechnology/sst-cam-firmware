#include "domain/vision/services/evaluation.hpp"

#include <gtest/gtest.h>

namespace sst::vision {
namespace {
// NOLINTBEGIN(readability-magic-numbers)
TEST(VisionEvaluation, CountsIdentitySwitchesAndMissedGroundTruth) {
    PlayerMetrics metrics;
    metrics.Observe({{7, {100, 100, 40, 90}}, {8, {300, 100, 40, 90}}},
                    {{1, DetectionClass::kPerson, {100, 100, 40, 90}},
                     {2, DetectionClass::kPerson, {300, 100, 40, 90}}});
    metrics.Observe({{7, {110, 100, 40, 90}}, {8, {310, 100, 40, 90}}},
                    {{2, DetectionClass::kPerson, {110, 100, 40, 90}}});
    EXPECT_EQ(metrics.gt_instances(), 4);
    EXPECT_EQ(metrics.matched_instances(), 3);
    EXPECT_EQ(metrics.id_switches(), 1);
    EXPECT_DOUBLE_EQ(metrics.continuity(), 0.75);
}

TEST(VisionEvaluation, UnmatchedGroundTruthDoesNotSwitchUntilDifferentIdReturns) {
    PlayerMetrics metrics;
    const std::vector<GroundTruthPerson> truth{{7, {100, 100, 40, 90}}};
    metrics.Observe(truth, {{1, DetectionClass::kPerson, {100, 100, 40, 90}}});
    metrics.Observe(truth, {});
    EXPECT_EQ(metrics.id_switches(), 0);
    metrics.Observe(truth, {{1, DetectionClass::kPerson, {100, 100, 40, 90}}});
    EXPECT_EQ(metrics.id_switches(), 0);
    metrics.Observe(truth, {});
    metrics.Observe(truth, {{2, DetectionClass::kPerson, {100, 100, 40, 90}}});
    EXPECT_EQ(metrics.id_switches(), 1);
    EXPECT_EQ(metrics.matched_instances(), 3);
}

TEST(VisionEvaluation, OverlappingGroundTruthUsesGlobalOneToOneMatchNotTruthOrder) {
    PlayerMetrics metrics;
    metrics.Observe({{7, {0, 0, 100, 100}}, {8, {200, 0, 100, 100}}},
                    {{1, DetectionClass::kPerson, {0, 0, 100, 100}},
                     {2, DetectionClass::kPerson, {200, 0, 100, 100}}});
    // GT 7 prefers track 2 locally, but taking it leaves GT 8 unmatched.
    metrics.Observe({{7, {0, 0, 100, 100}}, {8, {20, 0, 100, 100}}},
                    {{2, DetectionClass::kPerson, {5, 0, 100, 100}},
                     {1, DetectionClass::kPerson, {-20, 0, 100, 100}}});
    EXPECT_EQ(metrics.gt_instances(), 4);
    EXPECT_EQ(metrics.matched_instances(), 4);
    EXPECT_EQ(metrics.id_switches(), 0);
}

TEST(VisionEvaluation, NormalizesSwitchesByUniqueGroundTruthTracksIncludingUnmatched) {
    PlayerMetrics metrics;
    metrics.Observe({{7, {100, 100, 40, 90}}, {8, {300, 100, 40, 90}}},
                    {{1, DetectionClass::kPerson, {100, 100, 40, 90}}});
    metrics.Observe({{7, {110, 100, 40, 90}}, {8, {310, 100, 40, 90}}},
                    {{2, DetectionClass::kPerson, {110, 100, 40, 90}}});
    EXPECT_EQ(metrics.gt_tracks(), 2);
    EXPECT_EQ(metrics.id_switches(), 1);
    EXPECT_DOUBLE_EQ(metrics.id_switches_per_100_gt_tracks(), 50.0);
}

TEST(VisionEvaluation, EmptyGroundTruthHasNoSwitchRateDenominator) {
    PlayerMetrics metrics;
    metrics.Observe({}, {});
    EXPECT_EQ(metrics.gt_tracks(), 0);
    EXPECT_FALSE(metrics.has_gt_tracks());
}

TEST(VisionEvaluation, CountsHorizontalPanEdgeOnly) {
    PoseMetrics metrics;
    metrics.Observe({3750, 1080, 3200}, 0);
    metrics.Observe({1920, 1080, 3840}, 33'333'333);  // left
    metrics.Observe({3750, 1080, 3840}, 66'666'666);  // vertical edges only
    metrics.Observe({5580, 1080, 3840}, 99'999'999);  // right
    metrics.Observe({3750, 1080, 3200}, 133'333'332);
    metrics.Observe({3750, 900, 3200}, 166'666'665);      // top only
    metrics.Observe({3750, 1260, 3200}, 199'999'998);     // bottom only
    metrics.Observe({1920.1F, 1080, 3200}, 233'333'331);  // inside both boundaries
    metrics.Observe({1920, 1080, 3840}, 233'333'331);     // duplicate timestamp is not a tick
    EXPECT_EQ(metrics.output_ticks(), 8);
    EXPECT_EQ(metrics.edge_ticks(), 2);
    EXPECT_DOUBLE_EQ(metrics.time_at_edge_percent(), 25.0);
}

TEST(VisionEvaluation, EmptyPoseHasNoEdgeTimeDenominator) {
    PoseMetrics metrics;
    EXPECT_EQ(metrics.output_ticks(), 0);
    EXPECT_EQ(metrics.edge_ticks(), 0);
    EXPECT_FALSE(metrics.has_output_ticks());
}

TEST(VisionEvaluation, CountsJerkForNonUniformOutputTimestamps) {
    PoseMetrics metrics;
    metrics.Observe({3750, 1080, 3840}, 0);
    metrics.Observe({3850, 1080, 3840}, 1'000'000'000);
    metrics.Observe({3950, 1080, 3840}, 2'000'000'000);
    EXPECT_NEAR(metrics.mean_jerk(), 0, 0.00001);
    metrics.Observe({4050, 1080, 3440}, 3'000'000'000);
    EXPECT_GT(metrics.mean_jerk(), 0);
}

TEST(VisionEvaluation, ConstantAccelerationHasZeroJerk) {
    PoseMetrics metrics;
    metrics.Observe({3750, 1080, 3840}, 0);
    metrics.Observe({3760, 1080, 3840}, 1'000'000'000);
    metrics.Observe({3790, 1080, 3840}, 2'000'000'000);
    metrics.Observe({3840, 1080, 3840}, 3'000'000'000);
    EXPECT_NEAR(metrics.mean_jerk(), 0, 0.00001);
}

TEST(VisionEvaluation, DirectionReversalProducesJerk) {
    PoseMetrics metrics;
    metrics.Observe({3750, 1080, 3840}, 0);
    metrics.Observe({3760, 1080, 3840}, 1'000'000'000);
    metrics.Observe({3750, 1080, 3840}, 2'000'000'000);
    metrics.Observe({3740, 1080, 3840}, 3'000'000'000);
    EXPECT_GT(metrics.mean_jerk(), 0);
}

TEST(VisionEvaluation, VerticalCameraReversalProducesJerk) {
    PoseMetrics metrics;
    metrics.Observe({3750, 1080, 3840}, 0);
    metrics.Observe({3750, 1090, 3840}, 1'000'000'000);
    metrics.Observe({3750, 1080, 3840}, 2'000'000'000);
    metrics.Observe({3750, 1070, 3840}, 3'000'000'000);
    EXPECT_GT(metrics.mean_jerk(), 0);
}

TEST(VisionEvaluation, NoGroundTruthIsUnavailableNotPerfectContinuity) {
    PlayerMetrics metrics;
    EXPECT_EQ(metrics.gt_instances(), 0);
    EXPECT_FALSE(metrics.has_continuity());
}
// NOLINTEND(readability-magic-numbers)
}  // namespace
}  // namespace sst::vision

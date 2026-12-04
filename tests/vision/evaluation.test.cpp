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

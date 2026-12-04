#include <gtest/gtest.h>

#include "adapters/vision/rig-estimate-geometry.hpp"
#include "domain/vision/services/dedupe.hpp"

namespace sst::vision {
namespace {

// Synthetic fixture coordinates and confidences are intentionally literal.
// NOLINTBEGIN(readability-magic-numbers)

TEST(VisionGeometry, OverlappingViewsMapSameObjectToSamePanoramaBox) {
    RigEstimateGeometry geometry;
    const Detection left{
        0, DetectionClass::kPerson, DetectionRole::kPlayer, {3750, 900, 80, 160}, 0.8F};
    const Detection right{
        1, DetectionClass::kPerson, DetectionRole::kPlayer, {90, 900, 80, 160}, 0.9F};
    auto first = geometry.ToPanorama(left);
    auto second = geometry.ToPanorama(right);
    if (!first || !second) {
        FAIL() << "Both camera detections must map to the panorama";
        return;
    }
    EXPECT_NEAR(first->box.x, second->box.x, 1.0);
    EXPECT_NEAR(first->box.y, second->box.y, 1.0);
    auto unique = Dedupe({*first, *second});
    ASSERT_EQ(unique.size(), 1);
    EXPECT_EQ(unique[0].camera, 1);
}

TEST(VisionGeometry, NearbyDistinctPlayersAreNotCollapsed) {
    RigEstimateGeometry geometry;
    auto first = geometry.ToPanorama(
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3700, 850, 50, 120}, 0.8F});
    auto second = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {70, 980, 50, 120}, 0.9F});
    if (!first || !second) {
        FAIL() << "Both distinct players must map to the panorama";
        return;
    }
    EXPECT_EQ(Dedupe({*first, *second}).size(), 2);
}

TEST(VisionGeometry, InvalidCameraAndOutOfFrameBoxesAreRejected) {
    RigEstimateGeometry geometry;
    EXPECT_FALSE(geometry.ToPanorama(
        {2, DetectionClass::kBall, DetectionRole::kUnknown, {100, 100, 10, 10}, 0.8F}));
    EXPECT_FALSE(geometry.ToPanorama(
        {0, DetectionClass::kBall, DetectionRole::kUnknown, {3835, 100, 20, 20}, 0.8F}));
}

// NOLINTEND(readability-magic-numbers)
}  // namespace
}  // namespace sst::vision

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

TEST(VisionGeometry, JitteredCrossCameraDuplicateKeepsOnePlayer) {
    RigEstimateGeometry geometry;
    const auto left = geometry.ToPanorama(
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3700, 900, 50, 120}, 0.85F});
    const auto right = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {54, 902, 50, 120}, 0.75F});
    if (!left || !right) {
        FAIL() << "Both noisy views should project";
        return;
    }
    const auto unique = Dedupe({*left, *right});
    ASSERT_EQ(unique.size(), 1);
    EXPECT_EQ(unique[0].camera, 0);
}

TEST(VisionGeometry, ClippedCrossCameraDuplicateDoesNotCreateSecondTrack) {
    RigEstimateGeometry geometry;
    auto full = geometry.ToPanorama(
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3585, 933, 128, 213}, 0.9F});
    auto clipped = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {0, 933, 53, 213}, 0.9F});
    if (!full || !clipped) {
        FAIL() << "Both views should project the clipped person";
        return;
    }
    EXPECT_EQ(Dedupe({*full, *clipped}).size(), 1);
}

TEST(VisionGeometry, OverlappingDistinctPlayersWithPartialCrossCameraCoverageRemainSeparate) {
    RigEstimateGeometry geometry;
    auto left = geometry.ToPanorama(
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3585, 933, 128, 213}, 0.9F});
    auto right = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {0, 970, 60, 213}, 0.9F});
    if (!left || !right) {
        FAIL() << "Both distinct people should project";
        return;
    }
    EXPECT_EQ(Dedupe({*left, *right}).size(), 2);
}

TEST(VisionGeometry, FullViewWinsBeforeClippedNeighborAtSeam) {
    RigEstimateGeometry geometry;
    const std::vector<Detection> views{
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3836.06F, 258, 3.94F, 62}, 1.0F},
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {176.06F, 258, 29.3F, 62}, 1.0F},
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3832.4F, 256, 7.6F, 66}, 1.0F},
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {172.4F, 256, 40.28F, 66}, 1.0F},
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3803.1F, 254, 34.79F, 62}, 1.0F},
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {143.1F, 254, 34.79F, 62}, 1.0F},
    };
    std::vector<ProjectedDetection> mapped;
    for (const auto& view : views) {
        if (auto detection = geometry.ToPanorama(view)) {
            mapped.push_back(*detection);
        }
    }
    ASSERT_EQ(mapped.size(), views.size());
    const auto unique = Dedupe(mapped);
    ASSERT_EQ(unique.size(), 3);
    EXPECT_EQ(std::ranges::count_if(unique,
                                    [](const auto& person) {
                                        return person.camera == 1 &&
                                               std::abs(person.box.w - 29.3F) < 0.1F;
                                    }),
              1);
    EXPECT_EQ(std::ranges::count_if(unique,
                                    [](const auto& person) {
                                        return person.camera == 1 &&
                                               std::abs(person.box.w - 40.28F) < 0.1F;
                                    }),
              1);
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

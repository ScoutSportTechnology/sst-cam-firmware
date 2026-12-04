#include <gtest/gtest.h>

#include "adapters/vision/rig-estimate-geometry.hpp"
#include "domain/vision/services/dedupe.hpp"

namespace sst::vision {
namespace {

TEST(VisionGeometry, OverlappingViewsMapSameObjectToSamePanoramaBox) {
    RigEstimateGeometry geometry;
    const Detection left{0, DetectionClass::kPerson, DetectionRole::kPlayer, {3750, 900, 80, 160}, 0.8F};
    const Detection right{1, DetectionClass::kPerson, DetectionRole::kPlayer, {90, 900, 80, 160}, 0.9F};
    auto a = geometry.ToPanorama(left);
    auto b = geometry.ToPanorama(right);
    ASSERT_TRUE(a.has_value());
    ASSERT_TRUE(b.has_value());
    EXPECT_NEAR(a->box.x, b->box.x, 1.0);
    EXPECT_NEAR(a->box.y, b->box.y, 1.0);
    auto unique = Dedupe({*a, *b});
    ASSERT_EQ(unique.size(), 1);
    EXPECT_EQ(unique[0].camera, 1);
}

TEST(VisionGeometry, NearbyDistinctPlayersAreNotCollapsed) {
    RigEstimateGeometry geometry;
    auto a = geometry.ToPanorama({0, DetectionClass::kPerson, DetectionRole::kPlayer,
                                  {3700, 850, 50, 120}, 0.8F});
    auto b = geometry.ToPanorama({1, DetectionClass::kPerson, DetectionRole::kPlayer,
                                  {70, 980, 50, 120}, 0.9F});
    ASSERT_TRUE(a.has_value());
    ASSERT_TRUE(b.has_value());
    EXPECT_EQ(Dedupe({*a, *b}).size(), 2);
}

TEST(VisionGeometry, InvalidCameraAndOutOfFrameBoxesAreRejected) {
    RigEstimateGeometry geometry;
    EXPECT_FALSE(geometry.ToPanorama({2, DetectionClass::kBall, DetectionRole::kUnknown,
                                      {100, 100, 10, 10}, 0.8F}));
    EXPECT_FALSE(geometry.ToPanorama({0, DetectionClass::kBall, DetectionRole::kUnknown,
                                      {3835, 100, 20, 20}, 0.8F}));
}

}  // namespace
}  // namespace sst::vision

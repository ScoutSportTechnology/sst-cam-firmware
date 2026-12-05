#include <gtest/gtest.h>

#include "adapters/vision/replay-split-geometry.hpp"
#include "adapters/vision/rig-estimate-geometry.hpp"
#include "domain/vision/services/dedupe.hpp"

namespace sst::vision {
namespace {

// Synthetic fixture coordinates and confidences are intentionally literal.
// NOLINTBEGIN(readability-magic-numbers)

TEST(VisionGeometry, ReplaySplitUsesDeclaredOffsetsWithoutChangingRigEstimate) {
    ReplaySplitGeometry geometry({7500, 2160, 0, {{{3840, 2160, 0, 0}, {3840, 2160, 3660, 0}}}});
    const auto left = geometry.ToPanorama(
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3700, 900, 80, 160}, 0.8F});
    const auto right = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {40, 900, 80, 160}, 0.9F});
    if (!left || !right) {
        FAIL() << "Both replay observations should project";
        return;
    }
    EXPECT_FLOAT_EQ(left.value().box.x, 3700);
    EXPECT_FLOAT_EQ(right.value().box.x, 3700);
    EXPECT_FLOAT_EQ(right.value().box.y, 900);
    EXPECT_EQ(geometry.MaxReprojectionErrorPx(), 0);
    EXPECT_FALSE(geometry.ToPanorama(
        {2, DetectionClass::kPerson, DetectionRole::kPlayer, {40, 900, 80, 160}, 0.9F}));
    EXPECT_FALSE(geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {3800, 900, 80, 160}, 0.9F}));
}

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

TEST(VisionGeometry, CloseDistinctCrossCameraPlayersRemainSeparate) {
    RigEstimateGeometry geometry;
    const auto first = geometry.ToPanorama(
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3700, 900, 50, 120}, 0.9F});
    const auto second = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {54, 900, 50, 120}, 0.8F});
    if (!first || !second) {
        FAIL() << "Both nearby players should project";
        return;
    }
    EXPECT_EQ(Dedupe({*first, *second}).size(), 2);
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
    EXPECT_EQ(Dedupe({left.value(), right.value()}).size(), 2);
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

TEST(VisionGeometry, JitteredCrossCameraPlayerViewsFuseOnceRegardlessOfConfidenceOrder) {
    RigEstimateGeometry geometry;
    const auto left = geometry.ToPanorama(
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3750, 900, 80, 160}, 0.78F});
    const auto right = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {97, 902, 78, 158}, 0.92F});
    if (!left || !right) {
        FAIL() << "Both seam detections must project";
        return;
    }
    const std::vector<Track> predictions{
        {1, DetectionClass::kPerson, {3752, 901, 80, 160}, 0, 0, 0.9F}};
    for (const auto& views : {std::vector<ProjectedDetection>{left.value(), right.value()},
                              std::vector<ProjectedDetection>{right.value(), left.value()}}) {
        const auto fused = FusePersons(views, predictions);
        ASSERT_EQ(fused.size(), 1);
        EXPECT_EQ(fused.front().camera, 1);
    }
}

TEST(VisionGeometry, EmptySupportIsNotProofOfSharedSeamIdentity) {
    RigEstimateGeometry geometry;
    const auto left = geometry.ToPanorama(
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3750, 900, 80, 160}, 0.9F});
    const auto right = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {96, 900, 80, 160}, 0.9F});
    if (!left || !right) {
        FAIL() << "Both seam detections must project";
        return;
    }
    EXPECT_EQ(FusePersons({left.value(), right.value()}, {}).size(), 2);
}

TEST(VisionGeometry, AmbiguousCrossedTwoByTwoViewsAbstainRegardlessOfInputOrder) {
    RigEstimateGeometry geometry;
    const std::vector<Detection> observations{
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3750, 900, 80, 160}, 0.9F},
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3756, 900, 80, 160}, 0.8F},
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {92, 900, 80, 160}, 0.8F},
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {94, 900, 80, 160}, 0.9F},
    };
    std::vector<ProjectedDetection> mapped;
    mapped.reserve(observations.size());
    for (const auto& observation : observations) {
        const auto projected = geometry.ToPanorama(observation);
        if (!projected) {
            FAIL() << "Seam detection must project";
            return;
        }
        mapped.push_back(*projected);
    }
    EXPECT_EQ(FusePersons(mapped, {}).size(), 4);
    std::ranges::reverse(mapped);
    EXPECT_EQ(FusePersons(mapped, {}).size(), 4);
}

TEST(VisionGeometry, FullViewBeatsHigherConfidenceClippedSeamView) {
    RigEstimateGeometry geometry;
    const auto full = geometry.ToPanorama(
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3585, 933, 128, 213}, 0.72F});
    const auto clipped = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {0, 933, 53, 213}, 0.99F});
    if (!full || !clipped) {
        FAIL() << "Both seam detections must project";
        return;
    }
    const std::vector<Track> predictions{
        {1, DetectionClass::kPerson, {3600, 933, 110, 213}, 0, 0, 0.9F}};
    const auto fused = FusePersons({clipped.value(), full.value()}, predictions);
    ASSERT_EQ(fused.size(), 1);
    EXPECT_EQ(fused.front().camera, 0);
}

TEST(VisionGeometry, DifferentRolesDoNotFuseEvenWhenBoxesCoincide) {
    RigEstimateGeometry geometry;
    const auto player = geometry.ToPanorama(
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3750, 900, 80, 160}, 0.9F});
    const auto referee = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kReferee, {90, 900, 80, 160}, 0.9F});
    if (!player || !referee) {
        FAIL() << "Both seam detections must project";
        return;
    }
    EXPECT_EQ(FusePersons({player.value(), referee.value()}, {}).size(), 2);
}

TEST(VisionGeometry, PredictedDistinctIdentitiesBlockOtherwiseCompatiblePair) {
    RigEstimateGeometry geometry;
    const auto left = geometry.ToPanorama(
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3750, 900, 80, 160}, 0.9F});
    const auto right = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {96, 900, 80, 160}, 0.9F});
    if (!left || !right) {
        FAIL() << "Both seam detections must project";
        return;
    }
    const std::vector<Track> predictions{
        {1, DetectionClass::kPerson, {3735, 900, 80, 160}, 0, 0, 0.9F},
        {2, DetectionClass::kPerson, {3760, 900, 80, 160}, 0, 0, 0.9F}};
    EXPECT_EQ(FusePersons({left.value(), right.value()}, predictions).size(), 2);
}

TEST(VisionGeometry, OneSidedPredictedIdentityDoesNotGetErasedBySeamPair) {
    RigEstimateGeometry geometry;
    const auto left = geometry.ToPanorama(
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3750, 900, 80, 160}, 0.9F});
    const auto right = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {96, 900, 80, 160}, 0.9F});
    if (!left || !right) {
        FAIL() << "Both seam detections must project";
        return;
    }
    const std::vector<Track> predictions{
        {1, DetectionClass::kPerson, {3755, 900, 20, 160}, 0, 0, 0.9F}};
    EXPECT_EQ(FusePersons({left.value(), right.value()}, predictions).size(), 2);
}

TEST(VisionGeometry, ReplaySplitFusesOnlyUniqueNonidenticalProjectedViewsInEitherOrder) {
    ReplaySplitGeometry geometry({7500, 2160, 4, {{{3840, 2160, 0, 0}, {3840, 2160, 3660, 0}}}});
    const auto left = geometry.ToPanorama(
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3700, 900, 80, 160}, 0.7F});
    const auto right = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {42, 900, 80, 160}, 0.9F});
    if (!left || !right) {
        FAIL() << "Projection failed";
        return;
    }
    for (const auto& views : {std::vector<ProjectedDetection>{*left, *right},
                              std::vector<ProjectedDetection>{*right, *left}}) {
        const auto fused = FusePersons(views, {}, &geometry);
        ASSERT_EQ(fused.size(), 1);
        EXPECT_EQ(fused.front().camera, 1);
    }
    const auto outside = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {45, 900, 80, 160}, 0.9F});
    if (!outside) {
        FAIL() << "Projection failed";
        return;
    }
    EXPECT_EQ(FusePersons({*left, *outside}, {}, &geometry).size(), 2);
}

TEST(VisionGeometry, ReplaySplitNeverFusesExactCoincidenceOrCompetingPartners) {
    ReplaySplitGeometry geometry({7500, 2160, 4, {{{3840, 2160, 0, 0}, {3840, 2160, 3660, 0}}}});
    const auto left = geometry.ToPanorama(
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3700, 900, 80, 160}, 0.8F});
    const auto identical = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {40, 900, 80, 160}, 0.9F});
    const auto near = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {42, 900, 80, 160}, 0.9F});
    if (!left || !identical || !near) {
        FAIL() << "Projection failed";
        return;
    }
    EXPECT_EQ(FusePersons({*left, *identical}, {}, &geometry).size(), 2);
    EXPECT_EQ(FusePersons({*left, *identical, *near}, {}, &geometry).size(), 3);
    EXPECT_EQ(FusePersons({*near, *identical, *left}, {}, &geometry).size(), 3);
}

TEST(VisionGeometry, ReplaySplitPrefersUnclippedFullViewOverHigherConfidenceSliver) {
    ReplaySplitGeometry geometry({7500, 2160, 0, {{{3840, 2160, 0, 0}, {3840, 2160, 3660, 0}}}});
    const auto full = geometry.ToPanorama(
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3585, 933, 128, 213}, 0.72F});
    const auto sliver = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {0, 933, 53, 213}, 0.99F});
    if (!full || !sliver) {
        FAIL() << "Projection failed";
        return;
    }
    const auto fused = FusePersons({*sliver, *full}, {}, &geometry);
    ASSERT_EQ(fused.size(), 1);
    EXPECT_EQ(fused.front().camera, 0);
}

TEST(VisionGeometry, ReplaySplitKeepsDistinctClosePlayersAndConflictingPredictions) {
    ReplaySplitGeometry geometry({7500, 2160, 4, {{{3840, 2160, 0, 0}, {3840, 2160, 3660, 0}}}});
    const auto left = geometry.ToPanorama(
        {0, DetectionClass::kPerson, DetectionRole::kPlayer, {3700, 900, 80, 160}, 0.8F});
    const auto distinct = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {46, 900, 80, 160}, 0.9F});
    const auto near = geometry.ToPanorama(
        {1, DetectionClass::kPerson, DetectionRole::kPlayer, {42, 900, 80, 160}, 0.9F});
    if (!left || !distinct || !near) {
        FAIL() << "Projection failed";
        return;
    }
    EXPECT_EQ(FusePersons({*left, *distinct}, {}, &geometry).size(), 2);
    const std::vector<Track> established{
        {1, DetectionClass::kPerson, {3680, 900, 80, 160}, 0, 0, 0.9F},
        {2, DetectionClass::kPerson, {3730, 900, 80, 160}, 0, 0, 0.9F}};
    EXPECT_EQ(FusePersons({*left, *near}, established, &geometry).size(), 2);
}

TEST(VisionGeometry, BallCrossCameraDedupeKeepsExistingHighConfidenceChoice) {
    RigEstimateGeometry geometry;
    const auto left = geometry.ToPanorama(
        {0, DetectionClass::kBall, DetectionRole::kUnknown, {3750, 900, 20, 20}, 0.7F});
    const auto right = geometry.ToPanorama(
        {1, DetectionClass::kBall, DetectionRole::kUnknown, {90, 900, 20, 20}, 0.9F});
    if (!left || !right) {
        FAIL() << "Both seam detections must project";
        return;
    }
    const auto unique = Dedupe({left.value(), right.value()});
    ASSERT_EQ(unique.size(), 1);
    EXPECT_EQ(unique.front().camera, 1);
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

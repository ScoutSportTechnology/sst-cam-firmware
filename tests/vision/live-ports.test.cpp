#include "adapters/vision/domain-director.hpp"
#include "adapters/vision/domain-tracker.hpp"

#include <gtest/gtest.h>

#include "adapters/vision/rig-estimate-geometry.hpp"

namespace sst::vision {
namespace {

// NOLINTBEGIN(readability-magic-numbers)
TEST(LivePorts, PreservesSeamIdentitiesAndDirectsTowardTrackedAction) {
    RigEstimateGeometry geometry;
    DomainTracker tracker(geometry);
    DomainDirector director;
    const DetectionSet initial{1, 1'000'000'000, "replay", 0,
                               {{0, DetectionClass::kPerson, DetectionRole::kPlayer,
                                 {3700, 900, 80, 180}, 0.9F},
                                {1, DetectionClass::kPerson, DetectionRole::kPlayer,
                                 {40, 900, 80, 180}, 0.9F}}};
    const auto first = tracker.Update(initial);
    EXPECT_EQ(first.persons.size(), 2);
    auto next = initial;
    next.pair_id = 2;
    next.sensor_timestamp_ns += 66'666'667;
    next.detections[0].box.x += 5;
    next.detections[1].box.x += 5;
    const auto confirmed = tracker.Update(next);
    ASSERT_EQ(confirmed.persons.size(), 2);
    EXPECT_NEAR(confirmed.persons.front().box.x, 3710, 40);
    next.pair_id = 3;
    next.sensor_timestamp_ns += 66'666'667;
    const auto stable = tracker.Update(next);
    ASSERT_EQ(stable.persons.size(), 2);
    EXPECT_EQ(stable.persons.front().id, confirmed.persons.front().id);
    director.Pose({}, 1'000'000'000);
    const auto pose = director.Pose(stable, stable.sensor_timestamp_ns);
    EXPECT_LT(pose.center_x, 3750);
}

TEST(LivePorts, KeepsNonOverlappingViewsSeparate) {
    RigEstimateGeometry geometry;
    DomainTracker tracker(geometry);
    DetectionSet detections{1, 1'000'000'000, "replay", 0,
                            {{0, DetectionClass::kPerson, DetectionRole::kPlayer,
                              {500, 900, 80, 180}, 0.9F},
                             {1, DetectionClass::kPerson, DetectionRole::kPlayer,
                              {3000, 900, 80, 180}, 0.9F}}};
    tracker.Update(detections);
    detections.pair_id++;
    detections.sensor_timestamp_ns += 66'666'667;
    const auto confirmed = tracker.Update(detections);
    ASSERT_EQ(confirmed.persons.size(), 2);
    EXPECT_GT(confirmed.persons[1].box.x - confirmed.persons[0].box.x, 5000);
}
// NOLINTEND(readability-magic-numbers)
}  // namespace
}  // namespace sst::vision

#include <gtest/gtest.h>

#include <fmt/format.h>

#include "domain/vision/models/detection-set.hpp"
#include "domain/vision/models/formatter/detection-set-fmt.hpp"

TEST(DetectorContract, CarriesBothCameraPixelBoxesAndPairMetadata) {
    sst::vision::DetectionSet set{.pair_id = 42,
                                  .sensor_timestamp_ns = 123456,
                                  .source_id = "synthetic",
                                  .inference_latency_ns = 900,
                                  .detections = {{.camera = 0,
                                                  .kind = sst::vision::DetectionClass::kPerson,
                                                  .role = sst::vision::DetectionRole::kPlayer,
                                                  .box = {200, 300, 40, 90},
                                                  .confidence = 0.9F},
                                                 {.camera = 1,
                                                  .kind = sst::vision::DetectionClass::kBall,
                                                  .role = sst::vision::DetectionRole::kUnknown,
                                                  .box = {3500, 1000, 15, 15},
                                                  .confidence = 0.75F}}};
    ASSERT_EQ(set.detections.size(), 2);
    EXPECT_EQ(set.pair_id, 42);
    EXPECT_EQ(set.sensor_timestamp_ns, 123456);
    EXPECT_EQ(set.detections[1].camera, 1);
    EXPECT_EQ(set.detections[1].box.x, 3500);
    EXPECT_FALSE(fmt::format("{}", set).empty());
}

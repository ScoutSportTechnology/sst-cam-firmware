#include <fmt/format.h>
#include <gtest/gtest.h>

#include "domain/vision/models/detection-set.hpp"
#include "domain/vision/models/formatter/detection-set-fmt.hpp"

TEST(DetectorContract, CarriesBothCameraPixelBoxesAndPairMetadata) {
    constexpr std::uint64_t kPairId = 42;
    constexpr std::uint64_t kSensorTimestampNs = 123456;
    constexpr std::uint64_t kInferenceLatencyNs = 900;
    constexpr sst::vision::DetectionBox kPersonBox{200, 300, 40, 90};
    constexpr sst::vision::DetectionBox kBallBox{3500, 1000, 15, 15};
    constexpr float kPersonConfidence = 0.9F;
    constexpr float kBallConfidence = 0.75F;
    sst::vision::DetectionSet set{.pair_id = kPairId,
                                  .sensor_timestamp_ns = kSensorTimestampNs,
                                  .source_id = "synthetic",
                                  .inference_latency_ns = kInferenceLatencyNs,
                                  .detections = {{.camera = 0,
                                                  .kind = sst::vision::DetectionClass::kPerson,
                                                  .role = sst::vision::DetectionRole::kPlayer,
                                                  .box = kPersonBox,
                                                  .confidence = kPersonConfidence},
                                                 {.camera = 1,
                                                  .kind = sst::vision::DetectionClass::kBall,
                                                  .role = sst::vision::DetectionRole::kUnknown,
                                                  .box = kBallBox,
                                                  .confidence = kBallConfidence}}};
    ASSERT_EQ(set.detections.size(), 2);
    EXPECT_EQ(set.pair_id, kPairId);
    EXPECT_EQ(set.sensor_timestamp_ns, kSensorTimestampNs);
    EXPECT_EQ(set.detections[1].camera, 1);
    EXPECT_EQ(set.detections[1].box.x, kBallBox.x);
    EXPECT_FALSE(fmt::format("{}", set).empty());
}

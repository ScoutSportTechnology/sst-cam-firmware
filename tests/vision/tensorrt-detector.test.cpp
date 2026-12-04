#include "adapters/vision/tensorrt-detector.hpp"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <limits>

TEST(TensorRtDetector, DecodesPersonLogitsIntoClippedCameraPixelBoxes) {
    std::array<float, 2 * 300 * 4> dets{};
    std::array<float, 2 * 300 * 91> labels{};
    labels.fill(-10.0f);
    dets[0] = .5f;
    dets[1] = .5f;
    dets[2] = .25f;
    dets[3] = .5f;
    labels[0] = 0.0f;  // Sigmoid(0) is exactly the inclusive .5 threshold.
    constexpr int kSecond = 300;
    dets[kSecond * 4] = .95f;
    dets[kSecond * 4 + 1] = .1f;
    dets[kSecond * 4 + 2] = .2f;
    dets[kSecond * 4 + 3] = .4f;
    labels[kSecond * 91] = 2.0f;
    dets[4] = .5f;
    dets[5] = .5f;
    dets[6] = .2f;
    dets[7] = .2f;
    labels[91] = -0.1f;
    dets[8] = std::numeric_limits<float>::quiet_NaN();
    labels[182] = 3.0f;

    const auto result = sst::vision::TensorRtDetector::Decode(17, 1234, 100, 50, dets, labels);
    ASSERT_EQ(result.detections.size(), 2);
    EXPECT_EQ(result.pair_id, 17);
    EXPECT_EQ(result.sensor_timestamp_ns, 1234);
    EXPECT_EQ(result.source_id, "tensorrt");
    const auto& first = result.detections[0];
    EXPECT_EQ(first.camera, 0);
    EXPECT_EQ(first.kind, sst::vision::DetectionClass::kPerson);
    EXPECT_EQ(first.role, sst::vision::DetectionRole::kUnknown);
    EXPECT_FLOAT_EQ(first.confidence, .5f);
    EXPECT_FLOAT_EQ(first.box.x, 37.5f);
    EXPECT_FLOAT_EQ(first.box.y, 12.5f);
    EXPECT_FLOAT_EQ(first.box.w, 25.0f);
    EXPECT_FLOAT_EQ(first.box.h, 25.0f);
    const auto& second = result.detections[1];
    EXPECT_EQ(second.camera, 1);
    EXPECT_FLOAT_EQ(second.box.x, 85.0f);
    EXPECT_FLOAT_EQ(second.box.y, 0.0f);
    EXPECT_FLOAT_EQ(second.box.w, 15.0f);
    EXPECT_FLOAT_EQ(second.box.h, 15.0f);
}

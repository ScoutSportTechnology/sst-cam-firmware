#include "adapters/vision/tensorrt-detector.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>

TEST(TensorRtDetector, DecodesRecordedSoccerTrackPersonLogitsInCocoSlotOne) {
    constexpr std::size_t kCameraCount = 2;
    constexpr std::size_t kQueriesPerCamera = 300;
    constexpr std::size_t kBoxStride = 4;
    constexpr std::size_t kClassCount = 91;
    std::array<float, kCameraCount * kQueriesPerCamera * kBoxStride> dets{};
    std::array<float, kCameraCount * kQueriesPerCamera * kClassCount> labels{};
    constexpr float kBackgroundLogit = -10.0F;
    constexpr float kFirstBackground = -6.739478F;
    constexpr float kFirstPerson = 1.0075665F;
    constexpr float kSecondBackground = -6.7139115F;
    constexpr float kSecondPerson = 0.9568987F;
    labels.fill(kBackgroundLogit);
    // Recorded RF-DETR Small ONNX CPU output from licensed SoccerTrack v2 frame 0,
    // 117093.mp4. The raw tensor and attribution are under
    // /root/setup/vision-p2-detector-evidence/.
    constexpr std::array<float, 4> kFirstBox{0.67102146F, 0.33875665F, 0.00722538F, 0.07197303F};
    constexpr std::array<float, 4> kSecondBox{0.42866591F, 0.33139890F, 0.00773092F, 0.06684621F};
    std::copy(kFirstBox.begin(), kFirstBox.end(), dets.begin());
    std::copy(kSecondBox.begin(), kSecondBox.end(), dets.begin() + kBoxStride);
    labels[0] = kFirstBackground;
    labels[1] = kFirstPerson;
    labels[kClassCount] = kSecondBackground;
    labels[kClassCount + 1] = kSecondPerson;

    const auto result = sst::vision::TensorRtDetector::Decode(0, 1, 4096, 1080, dets, labels);
    ASSERT_EQ(result.detections.size(), 2);
    EXPECT_EQ(result.detections[0].camera, 0);
    EXPECT_NEAR(result.detections[0].box.x, 2733.7F, 1.0F);
    EXPECT_NEAR(result.detections[0].box.w, 29.6F, 1.0F);
    EXPECT_NEAR(result.detections[1].box.x, 1739.9F, 1.0F);
}

TEST(TensorRtDetector, DecodesPersonLogitsIntoClippedCameraPixelBoxes) {
    constexpr std::size_t kCameraCount = 2;
    constexpr std::size_t kQueriesPerCamera = 300;
    constexpr std::size_t kBoxStride = 4;
    constexpr std::size_t kClassCount = 91;
    constexpr std::size_t kSecondCameraQuery = kQueriesPerCamera;
    constexpr std::size_t kRejectedQuery = 1;
    constexpr std::size_t kNanQuery = 2;
    constexpr std::array<float, kBoxStride> kFirstBox{0.5F, 0.5F, 0.25F, 0.5F};
    constexpr std::array<float, kBoxStride> kClippedBox{0.95F, 0.1F, 0.2F, 0.4F};
    constexpr std::array<float, kBoxStride> kRejectedBox{0.5F, 0.5F, 0.2F, 0.2F};
    constexpr float kLowLogit = -10.0F;
    constexpr float kClippedLogit = 2.0F;
    constexpr float kRejectedLogit = -0.1F;
    constexpr float kNanLogit = 3.0F;
    std::array<float, kCameraCount * kQueriesPerCamera * kBoxStride> dets{};
    std::array<float, kCameraCount * kQueriesPerCamera * kClassCount> labels{};
    labels.fill(kLowLogit);
    std::copy(kFirstBox.begin(), kFirstBox.end(), dets.begin());
    labels[1] = 0.0F;  // Sigmoid(0) is exactly the inclusive .5 threshold.
    std::copy(kClippedBox.begin(), kClippedBox.end(),
              dets.begin() + kSecondCameraQuery * kBoxStride);
    labels[kSecondCameraQuery * kClassCount + 1] = kClippedLogit;
    std::copy(kRejectedBox.begin(), kRejectedBox.end(), dets.begin() + kRejectedQuery * kBoxStride);
    labels[kRejectedQuery * kClassCount + 1] = kRejectedLogit;
    dets[kNanQuery * kBoxStride] = std::numeric_limits<float>::quiet_NaN();
    labels[kNanQuery * kClassCount + 1] = kNanLogit;

    const auto result = sst::vision::TensorRtDetector::Decode(17, 1234, 100, 50, dets, labels);
    ASSERT_EQ(result.detections.size(), 2);
    EXPECT_EQ(result.pair_id, 17);
    EXPECT_EQ(result.sensor_timestamp_ns, 1234);
    EXPECT_EQ(result.source_id, "tensorrt");
    const auto& first = result.detections[0];
    EXPECT_EQ(first.camera, 0);
    EXPECT_EQ(first.kind, sst::vision::DetectionClass::kPerson);
    EXPECT_EQ(first.role, sst::vision::DetectionRole::kUnknown);
    EXPECT_FLOAT_EQ(first.confidence, 0.5F);
    EXPECT_FLOAT_EQ(first.box.x, 37.5F);
    EXPECT_FLOAT_EQ(first.box.y, 12.5F);
    EXPECT_FLOAT_EQ(first.box.w, 25.0F);
    EXPECT_FLOAT_EQ(first.box.h, 25.0F);
    const auto& second = result.detections[1];
    EXPECT_EQ(second.camera, 1);
    EXPECT_FLOAT_EQ(second.box.x, 85.0F);
    EXPECT_FLOAT_EQ(second.box.y, 0.0F);
    EXPECT_FLOAT_EQ(second.box.w, 15.0F);
    EXPECT_FLOAT_EQ(second.box.h, 15.0F);
}

#include <gtest/gtest.h>

#include <chrono>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "adapters/vision/replay-detector.hpp"
#include "adapters/vision/synthetic-detector.hpp"

namespace {
constexpr std::uint64_t kSensorTimestampNs = 123456;
constexpr auto kHeader =
    R"({"schema_version":1,"cameras":[{"id":0,"width":3840,"height":2160},{"id":1,"width":3840,"height":2160}],"source":"oracle","params":{}})";
constexpr auto kSet =
    R"({"pair_id":42,"sensor_timestamp_ns":123456,"source_id":"oracle","inference_latency_ns":900,"detections":[{"camera":1,"class":"ball","role":"unknown","box":{"x":3500,"y":1000,"w":15,"h":15},"confidence":0.75}]})";
}  // namespace

TEST(SyntheticDetector, MovesDeterministicallyAndPreservesPairIdentity) {
    sst::vision::SyntheticDetector detector;
    std::vector<sst::vision::DetectionSet> received;
    detector.SetResults([&](auto set) { received.push_back(std::move(set)); });
    sst::pipeline::FramePair pair;
    pair.pts = std::chrono::nanoseconds(kSensorTimestampNs);
    ASSERT_TRUE(detector.Submit(42, pair));
    ASSERT_TRUE(detector.Submit(43, pair));
    ASSERT_TRUE(detector.Submit(42, pair));
    ASSERT_EQ(received.size(), 3);
    EXPECT_EQ(received[0].pair_id, 42);
    EXPECT_EQ(received[0].sensor_timestamp_ns, 123456);
    EXPECT_NE(received[0].detections[0].box.x, received[1].detections[0].box.x);
    EXPECT_EQ(received[0].detections[0].box.x, received[2].detections[0].box.x);
}

TEST(ReplayDetector, ReadsJsonLinesAndPreservesCameraPixels) {
    std::istringstream input(std::string(kHeader) + "\n" + kSet + "\n");
    sst::vision::ReplayDetector detector(input);
    std::vector<sst::vision::DetectionSet> received;
    detector.SetResults([&](auto set) { received.push_back(std::move(set)); });
    sst::pipeline::FramePair pair;
    ASSERT_TRUE(detector.Submit(42, pair));
    ASSERT_EQ(received.size(), 1);
    EXPECT_EQ(received[0].source_id, "oracle");
    EXPECT_EQ(received[0].detections[0].camera, 1);
    EXPECT_EQ(received[0].detections[0].box.x, 3500);
    EXPECT_EQ(received[0].inference_latency_ns, 900);
    EXPECT_FALSE(detector.Submit(44, pair));
    EXPECT_EQ(detector.Skipped(), 1);
}

TEST(ReplayDetector, RejectsMalformedOrOutOfBoundsBoxes) {
    std::istringstream invalid_header(R"({"schema_version":2})");
    EXPECT_THROW(sst::vision::ReplayDetector detector(invalid_header), std::invalid_argument);
    const std::string invalid_set =
        R"({"pair_id":42,"sensor_timestamp_ns":123456,"source_id":"oracle","inference_latency_ns":900,"detections":[{"camera":1,"class":"ball","role":"unknown","box":{"x":3830,"y":1000,"w":15,"h":15},"confidence":0.75}]})";
    std::istringstream input(std::string(kHeader) + "\n" + invalid_set + "\n");
    EXPECT_THROW(sst::vision::ReplayDetector detector(input), std::invalid_argument);
}

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "adapters/vision/replay-evaluation.hpp"
#include "adapters/vision/rig-estimate-geometry.hpp"
#include "domain/vision/services/evaluation.hpp"

namespace sst::vision {
namespace {

TEST(VisionReplayEvaluation, ProcessesDetectorJsonlAndGroundTruthSidecar) {
    const auto root =
        std::filesystem::temp_directory_path() /
        ("vision-eval-" + std::to_string(std::hash<std::string>{}(
                              ::testing::UnitTest::GetInstance()->current_test_info()->name())));
    std::filesystem::create_directories(root);
    const auto replay = root / "replay.jsonl";
    const auto truth = root / "truth.jsonl";
    {
        std::ofstream stream(replay);
        stream
            << R"({"schema_version":1,"cameras":[{"id":0,"width":3840,"height":2160},{"id":1,"width":3840,"height":2160}],"source":"oracle","params":{}})"
            << '\n';
        stream
            << R"({"pair_id":0,"sensor_timestamp_ns":1000000000,"source_id":"oracle","inference_latency_ns":0,"detections":[{"camera":0,"class":"person","role":"player","box":{"x":1831.0546875,"y":200,"w":73.2421875,"h":160},"confidence":0.9}]})"
            << '\n';
    }
    {
        std::ofstream stream(truth);
        stream
            << R"({"schema_version":1,"frame_width":4096,"frame_height":1080,"fps":25,"source":"SoccerTrack v2/test"})"
            << '\n';
        stream
            << R"({"pair_id":0,"sensor_timestamp_ns":1000000000,"persons":[{"id":7,"box":{"x":1000,"y":100,"w":40,"h":80}}]})"
            << '\n';
    }
    RigEstimateGeometry geometry;
    const auto result = EvaluateReplay({replay, truth}, geometry);
    EXPECT_EQ(result.frames, 1);
    ASSERT_EQ(result.samples.size(), 1);
    EXPECT_EQ(result.samples.front().pair_id, 0);
    EXPECT_EQ(result.samples.front().timestamp_ns, 1'000'000'000);
    EXPECT_EQ(result.players.gt_instances(), 1);
    EXPECT_EQ(result.players.matched_instances(), 1);
    EXPECT_EQ(result.players.id_switches(), 0);
    EXPECT_EQ(result.ball_observations, 0);
    EXPECT_EQ(result.output_frames, 1);
    std::filesystem::remove_all(root);
}

TEST(VisionReplayEvaluation, EmitsThirtyHertzPoseBetweenSparseObservations) {
    const auto root = std::filesystem::temp_directory_path() / "vision-eval-cadence";
    std::filesystem::create_directories(root);
    const auto replay = root / "replay.jsonl";
    const auto truth = root / "truth.jsonl";
    {
        std::ofstream stream(replay);
        stream
            << R"({"schema_version":1,"cameras":[{"id":0,"width":3840,"height":2160},{"id":1,"width":3840,"height":2160}],"source":"oracle","params":{}})"
            << '\n';
        stream
            << R"({"pair_id":0,"sensor_timestamp_ns":0,"source_id":"oracle","inference_latency_ns":0,"detections":[]})"
            << '\n';
        stream
            << R"({"pair_id":10,"sensor_timestamp_ns":400000000,"source_id":"oracle","inference_latency_ns":0,"detections":[]})"
            << '\n';
    }
    {
        std::ofstream stream(truth);
        stream
            << R"({"schema_version":1,"frame_width":4096,"frame_height":1080,"fps":25,"source":"SoccerTrack v2/test"})"
            << '\n';
        stream << R"({"pair_id":0,"sensor_timestamp_ns":0,"persons":[]})" << '\n';
        stream << R"({"pair_id":10,"sensor_timestamp_ns":400000000,"persons":[]})" << '\n';
    }
    RigEstimateGeometry geometry;
    const auto result = EvaluateReplay({replay, truth}, geometry);
    EXPECT_EQ(result.frames, 2);
    EXPECT_EQ(result.output_frames, 14);
    EXPECT_EQ(result.pose.output_ticks(), 14);
    EXPECT_EQ(result.pose.edge_ticks(), 14);  // full-height crop touches the vertical boundary
    EXPECT_EQ(result.samples.size(), 2);
    std::filesystem::remove_all(root);
}

TEST(VisionReplayEvaluation, SamplePoseIsUpdatedAfterReplayObservation) {
    const auto root = std::filesystem::temp_directory_path() / "vision-eval-sample-pose";
    std::filesystem::create_directories(root);
    const auto replay = root / "replay.jsonl";
    const auto truth = root / "truth.jsonl";
    {
        std::ofstream stream(replay);
        stream
            << R"({"schema_version":1,"cameras":[{"id":0,"width":3840,"height":2160},{"id":1,"width":3840,"height":2160}],"source":"oracle","params":{}})"
            << '\n';
        stream
            << R"({"pair_id":0,"sensor_timestamp_ns":0,"source_id":"oracle","inference_latency_ns":0,"detections":[]})"
            << '\n';
        stream
            << R"({"pair_id":10,"sensor_timestamp_ns":400000000,"source_id":"oracle","inference_latency_ns":0,"detections":[{"camera":1,"class":"person","role":"player","box":{"x":3000,"y":1000,"w":20,"h":100},"confidence":0.9}]})"
            << '\n';
    }
    {
        std::ofstream stream(truth);
        stream
            << R"({"schema_version":1,"frame_width":4096,"frame_height":1080,"fps":25,"source":"SoccerTrack v2/test"})"
            << '\n';
        stream << R"({"pair_id":0,"sensor_timestamp_ns":0,"persons":[]})" << '\n';
        stream << R"({"pair_id":10,"sensor_timestamp_ns":400000000,"persons":[]})" << '\n';
    }
    RigEstimateGeometry geometry;
    const auto result = EvaluateReplay({replay, truth}, geometry);
    ASSERT_EQ(result.samples.size(), 2);
    EXPECT_GT(result.samples[1].pose.center_x, result.samples[0].pose.center_x);
    std::filesystem::remove_all(root);
}

TEST(VisionReplayEvaluation, RejectsMisalignedPairs) {
    const auto root = std::filesystem::temp_directory_path() / "vision-eval-misaligned";
    std::filesystem::create_directories(root);
    const auto replay = root / "replay.jsonl";
    const auto truth = root / "truth.jsonl";
    {
        std::ofstream stream(replay);
        stream
            << R"({"schema_version":1,"cameras":[{"id":0,"width":3840,"height":2160},{"id":1,"width":3840,"height":2160}],"source":"oracle","params":{}})"
            << '\n';
        stream
            << R"({"pair_id":4,"sensor_timestamp_ns":160000000,"source_id":"oracle","inference_latency_ns":0,"detections":[]})"
            << '\n';
    }
    {
        std::ofstream stream(truth);
        stream
            << R"({"schema_version":1,"frame_width":4096,"frame_height":1080,"fps":25,"source":"SoccerTrack v2/test"})"
            << '\n';
        stream << R"({"pair_id":5,"sensor_timestamp_ns":200000000,"persons":[]})" << '\n';
    }
    RigEstimateGeometry geometry;
    EXPECT_THROW(EvaluateReplay({replay, truth}, geometry), std::invalid_argument);
    std::filesystem::remove_all(root);
}

}  // namespace
}  // namespace sst::vision

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>

#include "adapters/vision/replay-detector.hpp"
#include "adapters/vision/replay-evaluation.hpp"
#include "adapters/vision/replay-split-geometry.hpp"
#include "adapters/vision/rig-estimate-geometry.hpp"
#include "domain/vision/services/evaluation.hpp"

namespace sst::vision {
namespace {

TEST(VisionReplayEvaluation, V2HeaderRequiresValidatedExactSplit) {
    const std::string geometry =
        R"("geometry":{"width":7500,"height":2160,"max_reprojection_error_px":0,"cameras":[{"id":0,"width":3840,"height":2160,"offset_x":0,"offset_y":0},{"id":1,"width":3840,"height":2160,"offset_x":3660,"offset_y":0}]})";
    const auto parse = [](const std::string& header) {
        std::istringstream stream(header + "\n");
        return ReplayDetector(stream).SplitGeometry();
    };
    const auto valid =
        std::string(
            R"({"schema_version":2,"source":"oracle","params":{},"cameras":[{"id":0,"width":3840,"height":2160},{"id":1,"width":3840,"height":2160}],)") +
        geometry + "}";
    const auto split = parse(valid);
    if (!split) {
        FAIL() << "Valid replay split metadata must parse";
        return;
    }
    EXPECT_EQ(split.value().cameras[1].offset_x, 3660);
    // Keep the outer camera declaration valid so each failure exercises v2 metadata.
    try {
        (void)parse(valid.substr(0, valid.find(",\"geometry\"")) + "}");
        FAIL() << "Missing v2 geometry accepted";
    } catch (const std::invalid_argument& error) {
        EXPECT_NE(std::string(error.what()).find("key 'geometry' not found"), std::string::npos);
    }
    const auto geometry_start = valid.find("\"geometry\"");
    for (const auto& [field, value] :
         {std::pair{"\"offset_x\":3660", "\"offset_x\":3659"},
          std::pair{"\"width\":7500", "\"width\":7499"},
          std::pair{"\"max_reprojection_error_px\":0", "\"max_reprojection_error_px\":-1"},
          std::pair{"\"offset_y\":0", "\"offset_y\":-1"}}) {
        auto bad = valid;
        bad.replace(bad.find(field, geometry_start), std::string(field).size(), value);
        EXPECT_THROW(parse(bad), std::invalid_argument) << field;
    }
    const auto camera_start = valid.find("\"id\":1", geometry_start);
    for (const auto& [field, value] :
         {std::pair{"\"id\":1", "\"id\":2"}, std::pair{"\"height\":2160", "\"height\":2161"},
          std::pair{"\"width\":3840", "\"width\":3839"}}) {
        auto bad = valid;
        bad.replace(bad.find(field, camera_start), std::string(field).size(), value);
        try {
            (void)parse(bad);
            FAIL() << "Invalid geometry camera metadata accepted: " << field;
        } catch (const std::invalid_argument& error) {
            EXPECT_STREQ(error.what(), "invalid replay split camera metadata") << field;
        }
    }
    auto nonfinite = valid;
    nonfinite.replace(nonfinite.find("\"max_reprojection_error_px\":0"),
                      std::string("\"max_reprojection_error_px\":0").size(),
                      "\"max_reprojection_error_px\":1e999");
    EXPECT_THROW(parse(nonfinite), std::invalid_argument);
    const auto with_jitter = [&](const std::string& jitter) {
        auto declared = valid;
        declared.replace(declared.find("\"params\":{}"), std::string("\"params\":{}").size(),
                         R"("params":{"jitter_px":)" + jitter + "}");
        return declared;
    };
    const auto jittered = parse(with_jitter("5.0"));
    ASSERT_TRUE(jittered.has_value());
    EXPECT_FLOAT_EQ(jittered.value().observation_jitter_px, 5.0F);
    for (const auto* bad : {"-1", "51", "1e300", "\"5\""}) {
        EXPECT_THROW(parse(with_jitter(bad)), std::invalid_argument) << bad;
    }
}

TEST(VisionReplayEvaluation, MetadataOnlyEvaluatorProjectsRightCameraExactly) {
    const auto root = std::filesystem::temp_directory_path() / "vision-v2-projects";
    std::filesystem::create_directories(root);
    const auto replay = root / "replay.jsonl";
    const auto truth = root / "truth.jsonl";
    {
        std::ofstream stream(replay);
        stream
            << R"({"schema_version":2,"source":"oracle","params":{},"cameras":[{"id":0,"width":3840,"height":2160},{"id":1,"width":3840,"height":2160}],"geometry":{"width":7500,"height":2160,"max_reprojection_error_px":0,"cameras":[{"id":0,"width":3840,"height":2160,"offset_x":0,"offset_y":0},{"id":1,"width":3840,"height":2160,"offset_x":3660,"offset_y":0}]}})"
            << '\n';
        stream
            << R"({"pair_id":0,"sensor_timestamp_ns":0,"source_id":"oracle","inference_latency_ns":0,"detections":[{"camera":1,"class":"person","role":"player","box":{"x":0,"y":200,"w":73.2421875,"h":160},"confidence":0.9}]})"
            << '\n';
    }
    {
        std::ofstream stream(truth);
        stream
            << R"({"schema_version":1,"frame_width":4096,"frame_height":1080,"fps":25,"source":"test"})"
            << '\n';
        stream
            << R"({"pair_id":0,"sensor_timestamp_ns":0,"persons":[{"id":7,"box":{"x":1998.848,"y":100,"w":40,"h":80}}]})"
            << '\n';
    }
    const auto result = EvaluateReplay({replay, truth});
    EXPECT_EQ(result.players.matched_instances(), 1);
    std::filesystem::remove_all(root);
}

TEST(VisionReplayEvaluation, MetadataOnlyEvaluatorRejectsV1WithoutGeometry) {
    const auto root = std::filesystem::temp_directory_path() / "vision-v2-required";
    std::filesystem::create_directories(root);
    const auto replay = root / "replay.jsonl";
    const auto truth = root / "truth.jsonl";
    {
        std::ofstream stream(replay);
        stream
            << R"({"schema_version":1,"cameras":[{"id":0,"width":3840,"height":2160},{"id":1,"width":3840,"height":2160}],"source":"oracle","params":{}})"
            << '\n';
    }
    {
        std::ofstream stream(truth);
        stream
            << R"({"schema_version":1,"frame_width":4096,"frame_height":1080,"fps":25,"source":"test"})"
            << '\n';
    }
    EXPECT_THROW(EvaluateReplay({replay, truth}), std::invalid_argument);
    std::filesystem::remove_all(root);
}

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
    EXPECT_EQ(result.pose.edge_ticks(), 0);  // centered full-height crop is not a pan edge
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
            << R"({"pair_id":9,"sensor_timestamp_ns":333333333,"source_id":"oracle","inference_latency_ns":0,"detections":[{"camera":1,"class":"person","role":"player","box":{"x":3000,"y":1000,"w":20,"h":100},"confidence":0.9}]})"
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
        stream << R"({"pair_id":9,"sensor_timestamp_ns":333333333,"persons":[]})" << '\n';
        stream << R"({"pair_id":10,"sensor_timestamp_ns":400000000,"persons":[]})" << '\n';
    }
    RigEstimateGeometry geometry;
    const auto result = EvaluateReplay({replay, truth}, geometry);
    ASSERT_EQ(result.samples.size(), 3);
    EXPECT_GT(result.samples[2].pose.center_x, result.samples[0].pose.center_x);
    std::filesystem::remove_all(root);
}

TEST(VisionReplayEvaluation, RejectsTrailingReplayPairsRegardlessOfIdOrder) {
    const auto root = std::filesystem::temp_directory_path() / "vision-eval-extra-replay";
    std::filesystem::create_directories(root);
    const auto replay = root / "replay.jsonl";
    const auto truth = root / "truth.jsonl";
    for (const int extra_id : {2, 8}) {
        {
            std::ofstream stream(replay);
            stream
                << R"({"schema_version":1,"cameras":[{"id":0,"width":3840,"height":2160},{"id":1,"width":3840,"height":2160}],"source":"oracle","params":{}})"
                << '\n';
            stream
                << R"({"pair_id":5,"sensor_timestamp_ns":200000000,"source_id":"oracle","inference_latency_ns":0,"detections":[]})"
                << '\n';
            stream
                << "{\"pair_id\":" << extra_id
                << R"(,"sensor_timestamp_ns":240000000,"source_id":"oracle","inference_latency_ns":0,"detections":[]})"
                << '\n';
        }
        {
            std::ofstream stream(truth);
            stream
                << R"({"schema_version":1,"frame_width":4096,"frame_height":1080,"fps":25,"source":"test"})"
                << '\n';
            stream << R"({"pair_id":5,"sensor_timestamp_ns":200000000,"persons":[]})" << '\n';
        }
        SCOPED_TRACE(extra_id);
        RigEstimateGeometry geometry;
        EXPECT_THROW(EvaluateReplay({replay, truth}, geometry), std::invalid_argument);
    }
    std::filesystem::remove_all(root);
}

TEST(VisionReplayEvaluation, RejectsNonIncreasingGroundTruthOrder) {
    const auto root = std::filesystem::temp_directory_path() / "vision-eval-out-of-order";
    std::filesystem::create_directories(root);
    const auto replay = root / "replay.jsonl";
    const auto truth = root / "truth.jsonl";
    struct Case {
        int first_id;
        int second_id;
        std::uint64_t first_ns;
        std::uint64_t second_ns;
    };
    for (const auto& test_case :
         {Case{2, 3, 200'000'000, 200'000'000}, Case{2, 3, 200'000'000, 160'000'000},
          Case{3, 2, 160'000'000, 200'000'000}}) {
        {
            std::ofstream stream(replay);
            stream
                << R"({"schema_version":1,"cameras":[{"id":0,"width":3840,"height":2160},{"id":1,"width":3840,"height":2160}],"source":"oracle","params":{}})"
                << '\n';
            for (const auto& [id, timestamp] :
                 {std::pair{test_case.first_id, test_case.first_ns},
                  std::pair{test_case.second_id, test_case.second_ns}}) {
                stream << "{\"pair_id\":" << id << ",\"sensor_timestamp_ns\":" << timestamp
                       << R"(,"source_id":"oracle","inference_latency_ns":0,"detections":[]})"
                       << '\n';
            }
        }
        {
            std::ofstream stream(truth);
            stream
                << R"({"schema_version":1,"frame_width":4096,"frame_height":1080,"fps":25,"source":"test"})"
                << '\n';
            for (const auto& [id, timestamp] :
                 {std::pair{test_case.first_id, test_case.first_ns},
                  std::pair{test_case.second_id, test_case.second_ns}}) {
                stream << "{\"pair_id\":" << id << ",\"sensor_timestamp_ns\":" << timestamp
                       << R"(,"persons":[]})" << '\n';
            }
        }
        SCOPED_TRACE(test_case.second_id);
        SCOPED_TRACE(test_case.second_ns);
        RigEstimateGeometry geometry;
        EXPECT_THROW(EvaluateReplay({replay, truth}, geometry), std::invalid_argument);
    }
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

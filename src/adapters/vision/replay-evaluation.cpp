#include "adapters/vision/replay-evaluation.hpp"

#include <fstream>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "adapters/vision/replay-detector.hpp"
#include "adapters/vision/replay-split-geometry.hpp"
#include "domain/vision/services/director.hpp"
#include "domain/vision/services/tracker.hpp"

namespace sst::vision {
namespace {
constexpr int kSourceWidth = 4096;
constexpr int kSourceHeight = 1080;
constexpr float kPanoramaScale = 7500.0F / static_cast<float>(kSourceWidth);
constexpr float kVerticalScale = 2.0F;
constexpr std::uint64_t kOutputFrameNs = 1'000'000'000 / 30;

[[nodiscard]] auto ReadLine(std::ifstream& stream, const char* what) -> nlohmann::json {
    std::string line;
    if (!std::getline(stream, line)) {
        throw std::invalid_argument(std::string("missing ") + what);
    }
    try {
        return nlohmann::json::parse(line);
    } catch (const nlohmann::json::exception& error) {
        throw std::invalid_argument(std::string("invalid ") + what + ": " + error.what());
    }
}

[[nodiscard]] auto ParseBox(const nlohmann::json& box) -> DetectionBox {
    return {box.at("x").get<float>(), box.at("y").get<float>(), box.at("w").get<float>(),
            box.at("h").get<float>()};
}

[[nodiscard]] auto ParseTruth(const nlohmann::json& row) -> std::vector<GroundTruthPerson> {
    std::vector<GroundTruthPerson> persons;
    for (const auto& item : row.at("persons")) {
        auto box = ParseBox(item.at("box"));
        box.x *= kPanoramaScale;
        box.y *= kVerticalScale;
        box.w *= kPanoramaScale;
        box.h *= kVerticalScale;
        persons.push_back({item.at("id").get<std::uint64_t>(), box});
    }
    return persons;
}
}  // namespace

auto EvaluateReplayImpl(const std::pair<std::filesystem::path, std::filesystem::path>& files,
                        const ICameraGeometry& geometry) -> ReplayEvaluation {
    std::ifstream replay_file(files.first);
    std::ifstream truth(files.second);
    if (!replay_file || !truth) {
        throw std::invalid_argument("cannot open replay or ground truth");
    }
    ReplayDetector detector(replay_file);
    const auto gt_header = ReadLine(truth, "ground truth header");
    if (gt_header.at("schema_version") != 1 || gt_header.at("frame_width") != kSourceWidth ||
        gt_header.at("frame_height") != kSourceHeight) {
        throw std::invalid_argument("unsupported vision replay schema or geometry");
    }
    Tracker tracker(geometry);
    Director director;
    ReplayEvaluation result;
    std::optional<TrackSet> latest_tracks;
    VirtualCameraPose last_pose;
    std::uint64_t output_index = 0;
    std::optional<std::uint64_t> previous_pair_id;
    std::optional<std::uint64_t> previous_timestamp_ns;
    std::string line;
    while (std::getline(truth, line)) {
        const auto ground_truth_frame = nlohmann::json::parse(line);
        const auto pair_id = ground_truth_frame.at("pair_id").get<std::uint64_t>();
        const auto timestamp_ns = ground_truth_frame.at("sensor_timestamp_ns").get<std::uint64_t>();
        if ((previous_pair_id && pair_id <= *previous_pair_id) ||
            (previous_timestamp_ns && timestamp_ns <= *previous_timestamp_ns)) {
            throw std::invalid_argument("ground truth pairs and timestamps must increase");
        }
        previous_pair_id = pair_id;
        previous_timestamp_ns = timestamp_ns;
        std::optional<DetectionSet> current_set;
        detector.SetResults([&](DetectionSet set) { current_set = std::move(set); });
        if (!detector.Submit(pair_id, {}) || !current_set) {
            throw std::invalid_argument("ground truth pair has no matching replay");
        }
        const auto& set = *current_set;
        if (pair_id != set.pair_id || timestamp_ns != set.sensor_timestamp_ns) {
            throw std::invalid_argument("replay and ground truth pair mismatch");
        }
        if (!latest_tracks) {
            output_index = set.sensor_timestamp_ns / kOutputFrameNs;
        } else {
            while (output_index * kOutputFrameNs < set.sensor_timestamp_ns) {
                const auto output_ns = output_index++ * kOutputFrameNs;
                last_pose = director.Pose(*latest_tracks, output_ns);
                result.pose.Observe(last_pose, output_ns);
                ++result.output_frames;
            }
        }
        const auto tracks = tracker.Update(set);
        result.players.Observe(ParseTruth(ground_truth_frame), tracks.persons);
        if (tracks.ball) {
            ++result.ball_observations;
        }
        latest_tracks = tracks;
        // The next output tick is the first one eligible to use this observation.
        const auto output_ns = output_index++ * kOutputFrameNs;
        last_pose = director.Pose(tracks, output_ns);
        result.pose.Observe(last_pose, output_ns);
        ++result.output_frames;
        result.samples.push_back({set.pair_id, set.sensor_timestamp_ns, output_ns, last_pose});
        ++result.frames;
    }
    if (!detector.Empty()) {
        throw std::invalid_argument("replay has unmatched pairs");
    }
    return result;
}

auto EvaluateReplay(const std::pair<std::filesystem::path, std::filesystem::path>& files,
                    const ICameraGeometry& geometry) -> ReplayEvaluation {
    return EvaluateReplayImpl(files, geometry);
}

auto EvaluateReplay(const std::pair<std::filesystem::path, std::filesystem::path>& files)
    -> ReplayEvaluation {
    std::ifstream replay_file(files.first);
    if (!replay_file) {
        throw std::invalid_argument("cannot open replay");
    }
    const ReplayDetector detector(replay_file);
    const auto metadata = detector.SplitGeometry();
    if (!metadata.has_value()) {
        throw std::invalid_argument("evaluation requires v2 replay split metadata");
    }
    const ReplaySplitGeometry split(metadata.value());
    return EvaluateReplayImpl(files, split);
}

}  // namespace sst::vision

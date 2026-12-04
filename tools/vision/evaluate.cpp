#include <exception>
#include <iostream>
#include <nlohmann/json.hpp>

#include "adapters/vision/replay-evaluation.hpp"
#include "adapters/vision/rig-estimate-geometry.hpp"

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "usage: sst_vision_evaluate REPLAY.jsonl TRUTH.jsonl\n";
        return 2;
    }
    try {
        const sst::vision::RigEstimateGeometry geometry;
        const auto result = sst::vision::EvaluateReplay({argv[1], argv[2]}, geometry);
        nlohmann::json output = {
            {"frames", result.frames},
            {"output_frames", result.output_frames},
            {"gt_instances", result.players.gt_instances()},
            {"matched_instances", result.players.matched_instances()},
            {"id_switches", result.players.id_switches()},
            {"gt_tracks", result.players.gt_tracks()},
            {"id_switches_per_100_gt_tracks",
             result.players.has_gt_tracks()
                 ? nlohmann::json(result.players.id_switches_per_100_gt_tracks())
                 : nlohmann::json(nullptr)},
            {"continuity", result.players.has_continuity()
                               ? nlohmann::json(result.players.continuity())
                               : nlohmann::json(nullptr)},
            {"normalized_mean_jerk", result.pose.mean_jerk()},
            {"edge_output_ticks", result.pose.edge_ticks()},
            {"time_at_edge_percent", result.pose.has_output_ticks()
                                         ? nlohmann::json(result.pose.time_at_edge_percent())
                                         : nlohmann::json(nullptr)},
            {"ball_observations", result.ball_observations},
            {"samples", nlohmann::json::array()}};
        for (const auto& sample : result.samples) {
            output["samples"].push_back({{"pair_id", sample.pair_id},
                                         {"timestamp_ns", sample.timestamp_ns},
                                         {"pose_timestamp_ns", sample.pose_timestamp_ns},
                                         {"center_x", sample.pose.center_x},
                                         {"center_y", sample.pose.center_y},
                                         {"crop_width", sample.pose.crop_width}});
        }
        std::cout << output.dump(2) << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "vision evaluation: " << error.what() << '\n';
        return 1;
    }
}

#pragma once

#include <cstdint>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "domain/vision/models/track-set.hpp"

namespace sst::vision {

struct GroundTruthPerson {
    std::uint64_t id{0};
    DetectionBox box;
};

class PlayerMetrics {
   public:
    auto Observe(const std::vector<GroundTruthPerson>& truth,
                 const std::vector<Track>& predicted) -> void;
    [[nodiscard]] auto gt_instances() const -> std::uint64_t { return gt_instances_; }
    [[nodiscard]] auto matched_instances() const -> std::uint64_t { return matched_instances_; }
    [[nodiscard]] auto id_switches() const -> std::uint64_t { return id_switches_; }
    [[nodiscard]] auto gt_tracks() const -> std::uint64_t { return gt_ids_.size(); }
    [[nodiscard]] auto has_gt_tracks() const -> bool { return !gt_ids_.empty(); }
    [[nodiscard]] auto id_switches_per_100_gt_tracks() const -> double;
    [[nodiscard]] auto has_continuity() const -> bool { return gt_instances_ != 0; }
    [[nodiscard]] auto continuity() const -> double;

   private:
    std::uint64_t gt_instances_{0};
    std::uint64_t matched_instances_{0};
    std::uint64_t id_switches_{0};
    std::unordered_set<std::uint64_t> gt_ids_;
    std::unordered_map<std::uint64_t, std::uint64_t> last_match_;
};

class PoseMetrics {
   public:
    auto Observe(VirtualCameraPose pose, std::uint64_t timestamp_ns) -> void;
    [[nodiscard]] auto mean_jerk() const -> double;
    [[nodiscard]] auto output_ticks() const -> std::uint64_t { return output_ticks_; }
    [[nodiscard]] auto edge_ticks() const -> std::uint64_t { return edge_ticks_; }
    [[nodiscard]] auto has_output_ticks() const -> bool { return output_ticks_ != 0; }
    [[nodiscard]] auto time_at_edge_percent() const -> double;

   private:
    std::optional<VirtualCameraPose> previous_;
    std::optional<std::uint64_t> previous_ns_;
    struct Motion {
        double x{0};
        double y{0};
        double zoom{0};
    };
    std::optional<Motion> previous_velocity_;
    std::optional<Motion> previous_acceleration_;
    double total_jerk_{0};
    std::uint64_t jerk_samples_{0};
    std::uint64_t output_ticks_{0};
    std::uint64_t edge_ticks_{0};
};

}  // namespace sst::vision

#include "domain/vision/services/evaluation.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <ranges>

namespace sst::vision {
namespace {
constexpr double kMatchIntersectionOverUnion = 0.5;
constexpr double kNsPerSecond = 1'000'000'000.0;
constexpr double kPanoramaWidth = 7500.0;
constexpr float kPanoramaHeight = 2160.0F;
constexpr float kOutputAspectRatio = 1080.0F / 1920.0F;

[[nodiscard]] auto IntersectionOverUnion(const DetectionBox& left,
                                         const DetectionBox& right) -> double {
    const double overlap_width =
        std::max(0.0, static_cast<double>(std::min(left.x + left.w, right.x + right.w) -
                                          std::max(left.x, right.x)));
    const double overlap_height =
        std::max(0.0, static_cast<double>(std::min(left.y + left.h, right.y + right.h) -
                                          std::max(left.y, right.y)));
    const double overlap = overlap_width * overlap_height;
    const double union_area = static_cast<double>(left.w * left.h + right.w * right.h) - overlap;
    return union_area > 0 ? overlap / union_area : 0;
}

[[nodiscard]] auto MatchScores(const std::vector<GroundTruthPerson>& truth,
                               const std::vector<Track>& predicted)
    -> std::vector<std::vector<double>> {
    // Each valid edge outweighs the total overlap from every other row.
    const auto rows = truth.size();
    std::vector<std::vector<double>> scores(rows, std::vector<double>(predicted.size() + rows, 0));
    for (std::size_t row = 0; row < rows; ++row) {
        for (std::size_t column = 0; column < predicted.size(); ++column) {
            if (predicted[column].kind != DetectionClass::kPerson) {
                continue;
            }
            const double overlap = IntersectionOverUnion(truth[row].box, predicted[column].box);
            if (overlap > kMatchIntersectionOverUnion) {
                scores[row][column] = static_cast<double>(rows) + 1 + overlap;
            }
        }
    }
    return scores;
}

struct AssignmentState {
    std::vector<double> potentials_row;
    std::vector<double> potentials_column;
    std::vector<std::size_t> matched_row;
    std::vector<std::size_t> predecessor;
};

[[nodiscard]] auto FindAugmentingColumn(const std::vector<std::vector<double>>& scores,
                                        AssignmentState& state) -> std::size_t {
    const auto columns = scores.front().size();
    std::size_t column = 0;
    std::vector<double> best(columns + 1, std::numeric_limits<double>::infinity());
    std::vector<bool> visited(columns + 1, false);
    do {
        visited[column] = true;
        const auto active_row = state.matched_row[column];
        double delta = std::numeric_limits<double>::infinity();
        std::size_t next = 0;
        for (std::size_t candidate = 1; candidate <= columns; ++candidate) {
            if (visited[candidate]) {
                continue;
            }
            const double reduced = -scores[active_row - 1][candidate - 1] -
                                   state.potentials_row[active_row] -
                                   state.potentials_column[candidate];
            if (reduced < best[candidate]) {
                best[candidate] = reduced;
                state.predecessor[candidate] = column;
            }
            if (best[candidate] < delta) {
                delta = best[candidate];
                next = candidate;
            }
        }
        for (std::size_t candidate = 0; candidate <= columns; ++candidate) {
            if (visited[candidate]) {
                state.potentials_row[state.matched_row[candidate]] += delta;
                state.potentials_column[candidate] -= delta;
            } else {
                best[candidate] -= delta;
            }
        }
        column = next;
    } while (state.matched_row[column] != 0);
    return column;
}

// Rectangular Hungarian assignment (rows <= columns), using negative scores as costs.
[[nodiscard]] auto BestMatching(const std::vector<std::vector<double>>& scores)
    -> std::vector<std::size_t> {
    const auto rows = scores.size();
    const auto columns = scores.front().size();
    AssignmentState state{std::vector<double>(rows + 1, 0), std::vector<double>(columns + 1, 0),
                          std::vector<std::size_t>(columns + 1, 0),
                          std::vector<std::size_t>(columns + 1, 0)};
    for (std::size_t row = 1; row <= rows; ++row) {
        state.matched_row[0] = row;
        auto column = FindAugmentingColumn(scores, state);
        do {
            const auto next = state.predecessor[column];
            state.matched_row[column] = state.matched_row[next];
            column = next;
        } while (column != 0);
    }
    return state.matched_row;
}
}  // namespace

auto PlayerMetrics::Observe(const std::vector<GroundTruthPerson>& truth,
                            const std::vector<Track>& predicted) -> void {
    gt_instances_ += truth.size();
    for (const auto& person : truth) {
        gt_ids_.insert(person.id);
    }
    if (truth.empty()) {
        return;
    }

    // Dummy columns represent misses; matching maximizes valid pairs before overlap.
    const auto scores = MatchScores(truth, predicted);
    const auto matched_row = BestMatching(scores);
    for (std::size_t column = 1; column <= predicted.size(); ++column) {
        const auto row = matched_row[column];
        if (row == 0 || scores[row - 1][column - 1] == 0) {
            continue;
        }
        ++matched_instances_;
        const auto previous = last_match_.find(truth[row - 1].id);
        if (previous != last_match_.end() && previous->second != predicted[column - 1].id) {
            ++id_switches_;
        }
        last_match_[truth[row - 1].id] = predicted[column - 1].id;
    }
}

auto PlayerMetrics::id_switches_per_100_gt_tracks() const -> double {
    return has_gt_tracks()
               ? 100.0 * static_cast<double>(id_switches_) / static_cast<double>(gt_ids_.size())
               : 0.0;
}

auto PlayerMetrics::continuity() const -> double {
    return has_continuity()
               ? static_cast<double>(matched_instances_) / static_cast<double>(gt_instances_)
               : 0.0;
}

auto PoseMetrics::Observe(VirtualCameraPose pose, std::uint64_t timestamp_ns) -> void {
    if (previous_ns_ && timestamp_ns <= *previous_ns_) {
        return;
    }
    ++output_ticks_;
    const float half_width = pose.crop_width * 0.5F;
    const float half_height = half_width * kOutputAspectRatio;
    if (pose.center_x <= half_width || pose.center_x >= kPanoramaWidth - half_width ||
        pose.center_y <= half_height || pose.center_y >= kPanoramaHeight - half_height) {
        ++edge_ticks_;
    }
    if (previous_ && previous_ns_) {
        const double seconds = static_cast<double>(timestamp_ns - *previous_ns_) / kNsPerSecond;
        const Motion velocity{(pose.center_x - previous_->center_x) / kPanoramaWidth / seconds,
                              (pose.center_y - previous_->center_y) / kPanoramaWidth / seconds,
                              (pose.crop_width - previous_->crop_width) / kPanoramaWidth / seconds};
        if (previous_velocity_) {
            const Motion acceleration{(velocity.x - previous_velocity_->x) / seconds,
                                      (velocity.y - previous_velocity_->y) / seconds,
                                      (velocity.zoom - previous_velocity_->zoom) / seconds};
            if (previous_acceleration_) {
                total_jerk_ += std::hypot(acceleration.x - previous_acceleration_->x,
                                          acceleration.y - previous_acceleration_->y,
                                          acceleration.zoom - previous_acceleration_->zoom) /
                               seconds;
                ++jerk_samples_;
            }
            previous_acceleration_ = acceleration;
        }
        previous_velocity_ = velocity;
    }
    previous_ = pose;
    previous_ns_ = timestamp_ns;
}

auto PoseMetrics::time_at_edge_percent() const -> double {
    return has_output_ticks()
               ? 100.0 * static_cast<double>(edge_ticks_) / static_cast<double>(output_ticks_)
               : 0.0;
}

auto PoseMetrics::mean_jerk() const -> double {
    return jerk_samples_ == 0 ? 0 : total_jerk_ / static_cast<double>(jerk_samples_);
}

}  // namespace sst::vision

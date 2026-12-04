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
}  // namespace

auto PlayerMetrics::Observe(const std::vector<GroundTruthPerson>& truth,
                            const std::vector<Track>& predicted) -> void {
    gt_instances_ += truth.size();
    std::vector<bool> claimed(predicted.size(), false);
    for (const auto& person : truth) {
        std::size_t best = predicted.size();
        double overlap = kMatchIntersectionOverUnion;
        for (std::size_t index = 0; index < predicted.size(); ++index) {
            if (claimed[index] || predicted[index].kind != DetectionClass::kPerson) {
                continue;
            }
            const double candidate = IntersectionOverUnion(person.box, predicted[index].box);
            if (candidate > overlap) {
                overlap = candidate;
                best = index;
            }
        }
        if (best == predicted.size()) {
            continue;
        }
        claimed[best] = true;
        ++matched_instances_;
        const auto previous = last_match_.find(person.id);
        if (previous != last_match_.end() && previous->second != predicted[best].id) {
            ++id_switches_;
        }
        last_match_[person.id] = predicted[best].id;
    }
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

auto PoseMetrics::mean_jerk() const -> double {
    return jerk_samples_ == 0 ? 0 : total_jerk_ / static_cast<double>(jerk_samples_);
}

}  // namespace sst::vision

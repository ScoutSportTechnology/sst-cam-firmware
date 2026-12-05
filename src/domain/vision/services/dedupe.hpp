#pragma once

#include <algorithm>
#include <cmath>
#include <ranges>
#include <vector>

#include "domain/vision/models/projected-detection.hpp"
#include "domain/vision/models/track-set.hpp"
#include "domain/vision/services/assignment.hpp"
#include "vision/ports/camera-geometry.hpp"

namespace sst::vision {

inline auto Dedupe(std::vector<ProjectedDetection> detections) -> std::vector<ProjectedDetection> {
    constexpr float kDuplicateIntersectionOverUnion = 0.5F;
    constexpr float kVerticalCenterTolerance = 0.1F;
    constexpr float kAlignedEdgeTolerance = 1.0F;
    std::ranges::sort(detections, [](const auto& first, const auto& second) {
        if (first.confidence != second.confidence) {
            return first.confidence > second.confidence;
        }
        return first.box.w * first.box.h > second.box.w * second.box.h;
    });
    std::vector<ProjectedDetection> unique;
    for (const auto& detection : detections) {
        const auto overlapping = [&](const auto& kept) {
            if (detection.kind != kept.kind || detection.camera == kept.camera) {
                return false;
            }
            const float left = std::max(detection.box.x, kept.box.x);
            const float top = std::max(detection.box.y, kept.box.y);
            const float right =
                std::min(detection.box.x + detection.box.w, kept.box.x + kept.box.w);
            const float bottom =
                std::min(detection.box.y + detection.box.h, kept.box.y + kept.box.h);
            const float intersection = std::max(0.0F, right - left) * std::max(0.0F, bottom - top);
            const float candidate_area = detection.box.w * detection.box.h;
            const float kept_area = kept.box.w * kept.box.h;
            const float vertical_centers =
                std::abs(detection.box.y + detection.box.h * 0.5F - kept.box.y - kept.box.h * 0.5F);
            const bool aligned_edge =
                std::abs(detection.box.x - kept.box.x) < kAlignedEdgeTolerance ||
                std::abs(detection.box.x + detection.box.w - kept.box.x - kept.box.w) <
                    kAlignedEdgeTolerance;
            return intersection / std::min(candidate_area, kept_area) >
                       kDuplicateIntersectionOverUnion &&
                   vertical_centers <
                       std::min(detection.box.h, kept.box.h) * kVerticalCenterTolerance &&
                   aligned_edge;
        };
        if (std::ranges::none_of(unique, overlapping)) {
            unique.push_back(detection);
        }
    }
    return unique;
}

namespace detail {
constexpr float kHalf = 0.5F;
[[nodiscard]] inline auto SeamCenterX(const DetectionBox& box) -> float {
    return box.x + box.w * kHalf;
}
[[nodiscard]] inline auto SeamCenterY(const DetectionBox& box) -> float {
    return box.y + box.h * kHalf;
}
[[nodiscard]] inline auto SeamClipped(const ProjectedDetection& detection) -> bool {
    constexpr float kCameraWidth = 3840.0F;
    constexpr float kOverlap = 180.0F;
    constexpr float kEdgeMargin = 2.0F;
    const float local_x = detection.box.x - (detection.camera == 1 ? kCameraWidth - kOverlap : 0);
    return local_x <= kEdgeMargin || local_x + detection.box.w >= kCameraWidth - kEdgeMargin;
}
[[nodiscard]] inline auto CompatibleSeamViews(const ProjectedDetection& left,
                                              const ProjectedDetection& right) -> bool {
    constexpr float kCenterTolerance = 0.15F;
    constexpr float kSizeTolerance = 0.4F;
    constexpr float kMinCoverage = 0.45F;
    if (left.kind != DetectionClass::kPerson || right.kind != DetectionClass::kPerson ||
        left.camera == right.camera ||
        (left.role != right.role && left.role != DetectionRole::kUnknown &&
         right.role != DetectionRole::kUnknown)) {
        return false;
    }
    const auto& left_box = left.box;
    const auto& right_box = right.box;
    const float min_width = std::min(left_box.w, right_box.w);
    const float min_height = std::min(left_box.h, right_box.h);
    const float overlap_x =
        std::max(0.0F, std::min(left_box.x + left_box.w, right_box.x + right_box.w) -
                           std::max(left_box.x, right_box.x));
    const float overlap_y =
        std::max(0.0F, std::min(left_box.y + left_box.h, right_box.y + right_box.h) -
                           std::max(left_box.y, right_box.y));
    const float horizontal_distance =
        SeamClipped(left) != SeamClipped(right)
            ? std::min(std::abs(left_box.x - right_box.x),
                       std::abs(left_box.x + left_box.w - right_box.x - right_box.w))
            : std::abs(SeamCenterX(left_box) - SeamCenterX(right_box));
    return horizontal_distance <= std::max(left_box.w, right_box.w) * kCenterTolerance &&
           std::abs(SeamCenterY(left_box) - SeamCenterY(right_box)) <=
               std::max(left_box.h, right_box.h) * kCenterTolerance &&
           min_width / std::max(left_box.w, right_box.w) >= kSizeTolerance &&
           min_height / std::max(left_box.h, right_box.h) >= kSizeTolerance &&
           overlap_x / min_width >= kMinCoverage && overlap_y / min_height >= kMinCoverage;
}
[[nodiscard]] inline auto SupportedSeamTracks(const ProjectedDetection& detection,
                                              const std::vector<Track>& predicted)
    -> std::vector<std::size_t> {
    constexpr float kPredictionTolerance = 0.35F;
    std::vector<std::size_t> supported;
    if (detection.kind != DetectionClass::kPerson) {
        return supported;
    }
    const auto& box = detection.box;
    for (std::size_t index = 0; index < predicted.size(); ++index) {
        const auto& candidate = predicted[index].box;
        if (std::abs(SeamCenterX(box) - SeamCenterX(candidate)) <=
                std::max(box.w, candidate.w) * kPredictionTolerance &&
            std::abs(SeamCenterY(box) - SeamCenterY(candidate)) <=
                std::max(box.h, candidate.h) * kPredictionTolerance) {
            supported.push_back(index);
        }
    }
    return supported;
}
[[nodiscard]] inline auto SameSeamIdentity(const std::vector<std::size_t>& left,
                                           const std::vector<std::size_t>& right) -> bool {
    if (left.empty() || right.empty()) {
        return false;
    }
    // Any evidence for different established identities forces abstention.
    return left.size() == 1 && right.size() == 1 && left.front() == right.front();
}
[[nodiscard]] inline auto SeamClipped(const ProjectedDetection& detection,
                                      const CameraFrameBounds& bounds) -> bool {
    constexpr float kEdgeMargin = 2.0F;
    const auto& box = detection.box;
    return box.x - static_cast<float>(bounds.offset_x) <= kEdgeMargin ||
           box.x + box.w >= static_cast<float>(bounds.offset_x + bounds.width) - kEdgeMargin ||
           box.y - static_cast<float>(bounds.offset_y) <= kEdgeMargin ||
           box.y + box.h >= static_cast<float>(bounds.offset_y + bounds.height) - kEdgeMargin;
}
[[nodiscard]] inline auto CompatibleExactViews(const ProjectedDetection& left,
                                               const ProjectedDetection& right,
                                               const ICameraGeometry& geometry,
                                               float error) -> double {
    if (left.kind != DetectionClass::kPerson || right.kind != DetectionClass::kPerson ||
        left.camera == right.camera ||
        (left.role != right.role && left.role != DetectionRole::kUnknown &&
         right.role != DetectionRole::kUnknown)) {
        return 0;
    }
    const auto left_bounds = geometry.CameraBounds(left.camera);
    const auto right_bounds = geometry.CameraBounds(right.camera);
    if (!left_bounds || !right_bounds) {
        return 0;
    }
    const auto& left_box = left.box;
    const auto& right_box = right.box;
    const float overlap_left = std::max(static_cast<float>(left_bounds->offset_x),
                                        static_cast<float>(right_bounds->offset_x));
    const float overlap_right =
        std::min(static_cast<float>(left_bounds->offset_x + left_bounds->width),
                 static_cast<float>(right_bounds->offset_x + right_bounds->width));
    if (overlap_left >= overlap_right || left_box.x >= overlap_right ||
        left_box.x + left_box.w <= overlap_left || right_box.x >= overlap_right ||
        right_box.x + right_box.w <= overlap_left) {
        return 0;
    }
    const float overlap_x =
        std::max(0.0F, std::min(left_box.x + left_box.w, right_box.x + right_box.w) -
                           std::max(left_box.x, right_box.x));
    const float overlap_y =
        std::max(0.0F, std::min(left_box.y + left_box.h, right_box.y + right_box.h) -
                           std::max(left_box.y, right_box.y));
    const float intersection = overlap_x * overlap_y;
    const float iou =
        intersection / (left_box.w * left_box.h + right_box.w * right_box.h - intersection);
    constexpr float kMinIoU = 0.45F;
    const bool different_clipping =
        SeamClipped(left, *left_bounds) != SeamClipped(right, *right_bounds);
    if (different_clipping
            ? intersection / std::min(left_box.w * left_box.h, right_box.w * right_box.h) < kMinIoU
            : iou < kMinIoU) {
        return 0;
    }
    const float delta_x =
        different_clipping
            ? std::min({std::abs(left_box.x - right_box.x),
                        std::abs(left_box.x + left_box.w - right_box.x - right_box.w),
                        std::abs(SeamCenterX(left_box) - SeamCenterX(right_box))})
            : std::abs(SeamCenterX(left_box) - SeamCenterX(right_box));
    const float delta_y = std::abs(SeamCenterY(left_box) - SeamCenterY(right_box));
    const float width_difference = std::abs(left_box.w - right_box.w);
    const float height_difference = std::abs(left_box.h - right_box.h);
    if (delta_x > error || delta_y > error || height_difference > error ||
        (!different_clipping && width_difference > error)) {
        return 0;
    }
    constexpr double kDistanceTieBreak = 0.01;
    return 1.0 + iou - (delta_x + delta_y) / (1.0 + error) * kDistanceTieBreak;
}
}  // namespace detail

[[nodiscard]] inline auto FuseExactPersons(std::vector<ProjectedDetection> detections,
                                           const std::vector<Track>& predicted,
                                           const ICameraGeometry& geometry,
                                           float error) -> std::vector<ProjectedDetection>;

// Caller supplies confirmed/lost person predictions at this batch's timestamp.
[[nodiscard]] inline auto FusePersons(
    std::vector<ProjectedDetection> detections, const std::vector<Track>& predicted,
    const ICameraGeometry* geometry = nullptr) -> std::vector<ProjectedDetection> {
    if (geometry != nullptr) {
        if (const auto error = geometry->MaxReprojectionErrorPx()) {
            return FuseExactPersons(std::move(detections), predicted, *geometry, *error);
        }
    }
    std::vector<std::vector<bool>> edges(detections.size(),
                                         std::vector<bool>(detections.size(), false));
    std::vector<std::vector<std::size_t>> supported;
    supported.reserve(detections.size());
    for (const auto& detection : detections) {
        supported.push_back(detail::SupportedSeamTracks(detection, predicted));
    }
    for (std::size_t left = 0; left < detections.size(); ++left) {
        for (std::size_t right = left + 1; right < detections.size(); ++right) {
            edges[left][right] = edges[right][left] =
                detail::CompatibleSeamViews(detections[left], detections[right]) &&
                detail::SameSeamIdentity(supported[left], supported[right]);
        }
    }
    std::vector<bool> removed(detections.size(), false);
    for (std::size_t left = 0; left < detections.size(); ++left) {
        for (std::size_t right = left + 1; right < detections.size(); ++right) {
            if (!edges[left][right] || std::ranges::count(edges[left], true) != 1 ||
                std::ranges::count(edges[right], true) != 1) {
                continue;
            }
            const bool keep_left =
                detail::SeamClipped(detections[left]) != detail::SeamClipped(detections[right])
                    ? !detail::SeamClipped(detections[left])
                    : detections[left].confidence >= detections[right].confidence;
            removed[keep_left ? right : left] = true;
        }
    }
    std::vector<ProjectedDetection> fused;
    for (std::size_t index = 0; index < detections.size(); ++index) {
        if (!removed[index]) {
            fused.push_back(detections[index]);
        }
    }
    return fused;
}

// The unique-partner and established-track checks deliberately abstain on ambiguity.
// NOLINTNEXTLINE(readability-function-cognitive-complexity)
[[nodiscard]] inline auto FuseExactPersons(std::vector<ProjectedDetection> detections,
                                           const std::vector<Track>& predicted,
                                           const ICameraGeometry& geometry,
                                           float error) -> std::vector<ProjectedDetection> {
    std::vector<std::size_t> left;
    std::vector<std::size_t> right;
    left.reserve(detections.size());
    right.reserve(detections.size());
    for (std::size_t index = 0; index < detections.size(); ++index) {
        if (detections[index].kind == DetectionClass::kPerson &&
            geometry.CameraBounds(detections[index].camera)) {
            (detections[index].camera == 0 ? left : right).push_back(index);
        }
    }
    if (left.empty() || right.empty()) {
        return detections;
    }
    std::vector<std::vector<double>> scores(left.size(),
                                            std::vector<double>(right.size() + left.size(), 0));
    std::vector<std::size_t> left_degree(left.size(), 0);
    std::vector<std::size_t> right_degree(right.size(), 0);
    std::vector<std::vector<std::size_t>> supported;
    supported.reserve(detections.size());
    for (const auto& detection : detections) {
        supported.push_back(detail::SupportedSeamTracks(detection, predicted));
    }
    for (std::size_t row = 0; row < left.size(); ++row) {
        for (std::size_t column = 0; column < right.size(); ++column) {
            const auto candidate = detail::CompatibleExactViews(
                detections[left[row]], detections[right[column]], geometry, error);
            if (candidate > 0) {
                ++left_degree[row];
                ++right_degree[column];
                if ((supported[left[row]].empty() && supported[right[column]].empty()) ||
                    detail::SameSeamIdentity(supported[left[row]], supported[right[column]])) {
                    scores[row][column] = candidate;
                }
            }
        }
    }
    const auto assignment = BestAssignment(scores);
    std::vector<bool> removed(detections.size(), false);
    for (std::size_t column = 1; column <= right.size(); ++column) {
        const auto row = assignment[column];
        if (row == 0 || scores[row - 1][column - 1] <= 0 || left_degree[row - 1] != 1 ||
            right_degree[column - 1] != 1) {
            continue;
        }
        const auto left_index = left[row - 1];
        const auto right_index = right[column - 1];
        const auto& first_box = detections[left_index].box;
        const auto& second_box = detections[right_index].box;
        if (first_box.x == second_box.x && first_box.y == second_box.y &&
            first_box.w == second_box.w && first_box.h == second_box.h) {
            continue;
        }
        const auto left_bounds = geometry.CameraBounds(detections[left_index].camera);
        const auto right_bounds = geometry.CameraBounds(detections[right_index].camera);
        const bool clipped_a = detail::SeamClipped(detections[left_index], *left_bounds);
        const bool clipped_b = detail::SeamClipped(detections[right_index], *right_bounds);
        const bool keep_left = clipped_a != clipped_b ? !clipped_a
                                                      : detections[left_index].confidence >=
                                                            detections[right_index].confidence;
        removed[keep_left ? right_index : left_index] = true;
    }
    std::vector<ProjectedDetection> fused;
    for (std::size_t index = 0; index < detections.size(); ++index) {
        if (!removed[index]) {
            fused.push_back(detections[index]);
        }
    }
    return fused;
}

}  // namespace sst::vision

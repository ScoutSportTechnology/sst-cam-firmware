#pragma once

#include <algorithm>
#include <cmath>
#include <ranges>
#include <vector>

#include "domain/vision/models/projected-detection.hpp"
#include "domain/vision/models/track-set.hpp"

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
}  // namespace detail

// Caller supplies confirmed/lost person predictions at this batch's timestamp.
[[nodiscard]] inline auto FusePersons(std::vector<ProjectedDetection> detections,
                                      const std::vector<Track>& predicted)
    -> std::vector<ProjectedDetection> {
    std::vector<std::vector<bool>> edges(detections.size(),
                                         std::vector<bool>(detections.size(), false));
    std::vector<std::vector<std::size_t>> supported;
    supported.reserve(detections.size());
    for (const auto& detection : detections) {
        supported.push_back(detail::SupportedSeamTracks(detection, predicted));
    }
    for (std::size_t left = 0; left < detections.size(); ++left) {
        for (std::size_t right = left + 1; right < detections.size(); ++right) {
            const auto& left_box = detections[left].box;
            const auto& right_box = detections[right].box;
            const bool exact_box = left_box.x == right_box.x && left_box.y == right_box.y &&
                                   left_box.w == right_box.w && left_box.h == right_box.h;
            edges[left][right] = edges[right][left] =
                !exact_box && detail::CompatibleSeamViews(detections[left], detections[right]) &&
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

}  // namespace sst::vision

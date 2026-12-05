#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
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

namespace detail {
struct SplitView {
    std::array<float, 4> edges;  // left, top, right, bottom in panorama pixels
    std::array<bool, 4> clipped;
};

[[nodiscard]] inline auto ToSplitView(const ProjectedDetection& detection,
                                      const CameraFrameBounds& bounds) -> SplitView {
    constexpr float kEdgeEpsilon = 0.5F;
    const auto& box = detection.box;
    const auto left = static_cast<float>(bounds.offset_x);
    const auto top = static_cast<float>(bounds.offset_y);
    const float right = left + static_cast<float>(bounds.width);
    const float bottom = top + static_cast<float>(bounds.height);
    return {{box.x, box.y, box.x + box.w, box.y + box.h},
            {box.x <= left + kEdgeEpsilon, box.y <= top + kEdgeEpsilon,
             box.x + box.w >= right - kEdgeEpsilon, box.y + box.h >= bottom - kEdgeEpsilon}};
}

// Worst disagreement over edges both views see; a clipped edge only bounds the other view's
// edge from one side. Needs one horizontal and one vertical edge seen by both, else no evidence.
[[nodiscard]] inline auto SplitResidual(const SplitView& first,
                                        const SplitView& second) -> std::optional<float> {
    constexpr std::size_t kSides = 4;
    constexpr std::size_t kFarSide = 2;
    float worst = 0;
    std::array<bool, 2> compared{false, false};
    for (std::size_t side = 0; side < kSides; ++side) {
        const float sign = side < kFarSide ? 1.0F : -1.0F;
        const float delta = first.edges.at(side) - second.edges.at(side);
        if (!first.clipped.at(side) && !second.clipped.at(side)) {
            worst = std::max(worst, std::abs(delta));
            compared.at(side % 2) = true;
        } else if (first.clipped.at(side) != second.clipped.at(side)) {
            // The clipped edge hides the true extent, which lies beyond the frame edge.
            worst = std::max(worst, (first.clipped.at(side) ? -delta : delta) * sign);
        }
    }
    if (!compared[0] || !compared[1]) {
        return std::nullopt;
    }
    return worst;
}

[[nodiscard]] inline auto ClippedSides(const SplitView& view) -> std::ptrdiff_t {
    return std::ranges::count(view.clipped, true);
}

using Residuals = std::vector<std::vector<std::optional<float>>>;

// A matched pair needs a clear margin over every other candidate for either of its views.
[[nodiscard]] inline auto Contested(const Residuals& residuals, std::size_t row,
                                    std::size_t column) -> bool {
    constexpr float kCompetitionMarginPx = 4.0F;
    const float best = residuals[row][column].value_or(0.0F);
    const auto close = [&](const std::optional<float>& residual) {
        return residual && *residual - best < kCompetitionMarginPx;
    };
    for (std::size_t other = 0; other < residuals[row].size(); ++other) {
        if (other != column && close(residuals[row][other])) {
            return true;
        }
    }
    for (std::size_t other = 0; other < residuals.size(); ++other) {
        if (other != row && close(residuals[other][column])) {
            return true;
        }
    }
    return false;
}

// Keep the less clipped view, then the larger box, then the more confident one.
[[nodiscard]] inline auto KeepFirst(const ProjectedDetection& first, const SplitView& first_view,
                                    const ProjectedDetection& second,
                                    const SplitView& second_view) -> bool {
    const auto first_clipped = ClippedSides(first_view);
    const auto second_clipped = ClippedSides(second_view);
    if (first_clipped != second_clipped) {
        return first_clipped < second_clipped;
    }
    const float first_area = first.box.w * first.box.h;
    const float second_area = second.box.w * second.box.h;
    if (first_area != second_area) {
        return first_area > second_area;
    }
    return first.confidence >= second.confidence;
}

[[nodiscard]] inline auto CompatibleRoles(const ProjectedDetection& first,
                                          const ProjectedDetection& second) -> bool {
    return first.role == second.role || first.role == DetectionRole::kUnknown ||
           second.role == DetectionRole::kUnknown;
}

// A clipped axis narrower than the jitter allowance carries no usable edge evidence: its one
// unclipped edge sits within jitter of the frame edge, so any neighbour ending there would match.
// With zero declared jitter every exact sliver stays resolvable.
[[nodiscard]] inline auto ResolvableWithin(const SplitView& view, float tolerance) -> bool {
    constexpr std::size_t kRight = 2;
    constexpr std::size_t kBottom = 3;
    const bool horizontal_clipped = view.clipped[0] || view.clipped[kRight];
    const bool vertical_clipped = view.clipped[1] || view.clipped[kBottom];
    return (!horizontal_clipped || view.edges[kRight] - view.edges[0] > tolerance) &&
           (!vertical_clipped || view.edges[kBottom] - view.edges[1] > tolerance);
}

struct CameraIndices {
    const std::vector<std::size_t>& rows;     // camera 0 detection indices
    const std::vector<std::size_t>& columns;  // camera 1 detection indices
};

// Edge residual of every role-compatible cross-camera pair within tolerance.
[[nodiscard]] inline auto SplitResiduals(const std::vector<ProjectedDetection>& detections,
                                         const std::vector<SplitView>& views, CameraIndices cameras,
                                         float tolerance) -> Residuals {
    Residuals residuals(cameras.rows.size(),
                        std::vector<std::optional<float>>(cameras.columns.size()));
    for (std::size_t row = 0; row < cameras.rows.size(); ++row) {
        for (std::size_t column = 0; column < cameras.columns.size(); ++column) {
            const auto first = cameras.rows[row];
            const auto second = cameras.columns[column];
            if (!CompatibleRoles(detections[first], detections[second])) {
                continue;
            }
            const auto residual = SplitResidual(views[first], views[second]);
            if (residual && *residual <= tolerance) {
                residuals[row][column] = residual;
            }
        }
    }
    return residuals;
}
}  // namespace detail

// Cross-camera person fusion for geometry with declared bounds and reprojection error.
[[nodiscard]] inline auto FuseSplitViews(std::vector<ProjectedDetection> detections,
                                         const ICameraGeometry& geometry)
    -> std::vector<ProjectedDetection> {
    constexpr float kRoundingPx = 1.0F;
    // Two independently jittered views differ by sqrt(2) sigma per axis; 3 sigma keeps ~95%.
    constexpr float kJitterSigmas = 3.0F;
    const float jitter_allowance = kJitterSigmas * geometry.ObservationJitterPx();
    const float tolerance =
        geometry.MaxReprojectionErrorPx().value_or(0.0F) + kRoundingPx + jitter_allowance;
    std::vector<std::size_t> rows;
    std::vector<std::size_t> columns;
    std::vector<detail::SplitView> views(detections.size());
    for (std::size_t index = 0; index < detections.size(); ++index) {
        const auto& detection = detections[index];
        const auto bounds = geometry.CameraBounds(detection.camera);
        if (detection.kind != DetectionClass::kPerson || !bounds || detection.camera > 1) {
            continue;
        }
        views[index] = detail::ToSplitView(detection, *bounds);
        if (!detail::ResolvableWithin(views[index], jitter_allowance)) {
            continue;  // kept unfused
        }
        (detection.camera == 0 ? rows : columns).push_back(index);
    }
    if (rows.empty() || columns.empty()) {
        return detections;
    }
    const auto residuals = detail::SplitResiduals(detections, views, {rows, columns}, tolerance);
    // Zero-score dummy columns let any view stay unpaired.
    std::vector<std::vector<double>> scores(rows.size(),
                                            std::vector<double>(columns.size() + rows.size(), 0));
    for (std::size_t row = 0; row < rows.size(); ++row) {
        for (std::size_t column = 0; column < columns.size(); ++column) {
            scores[row][column] =
                residuals[row][column]
                    ? static_cast<double>(tolerance - *residuals[row][column]) + 1.0
                    : 0.0;
        }
    }
    const auto assignment = BestAssignment(scores);
    std::vector<bool> removed(detections.size(), false);
    for (std::size_t column = 0; column < columns.size(); ++column) {
        const auto assigned = assignment[column + 1];
        if (assigned == 0 || !residuals[assigned - 1][column] ||
            detail::Contested(residuals, assigned - 1, column)) {
            continue;
        }
        const auto first = rows[assigned - 1];
        const auto second = columns[column];
        const bool keep_first =
            detail::KeepFirst(detections[first], views[first], detections[second], views[second]);
        removed[keep_first ? second : first] = true;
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

#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "domain/vision/models/projected-detection.hpp"

namespace sst::vision {

inline auto Dedupe(std::vector<ProjectedDetection> detections) -> std::vector<ProjectedDetection> {
    constexpr float kDuplicateIntersectionOverUnion = 0.5F;
    constexpr float kVerticalCenterTolerance = 0.1F;
    constexpr float kCenterTolerance = 0.35F;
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
            const float horizontal_centers =
                std::abs(detection.box.x + detection.box.w * 0.5F - kept.box.x - kept.box.w * 0.5F);
            const bool aligned_edge =
                std::abs(detection.box.x - kept.box.x) < 1.0F ||
                std::abs(detection.box.x + detection.box.w - kept.box.x - kept.box.w) < 1.0F;
            return intersection / std::min(candidate_area, kept_area) >
                       kDuplicateIntersectionOverUnion &&
                   vertical_centers <
                       std::min(detection.box.h, kept.box.h) * kVerticalCenterTolerance &&
                   (aligned_edge ||
                    horizontal_centers <
                        std::min(detection.box.w, kept.box.w) * kCenterTolerance);
        };
        if (std::ranges::none_of(unique, overlapping)) {
            unique.push_back(detection);
        }
    }
    return unique;
}

}  // namespace sst::vision

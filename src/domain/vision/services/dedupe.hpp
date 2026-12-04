#pragma once

#include <algorithm>
#include <vector>

#include "domain/vision/models/projected-detection.hpp"

namespace sst::vision {

inline std::vector<ProjectedDetection> Dedupe(std::vector<ProjectedDetection> detections) {
    std::ranges::sort(detections, [](const auto& a, const auto& b) {
        return a.confidence > b.confidence;
    });
    std::vector<ProjectedDetection> unique;
    for (const auto& detection : detections) {
        const auto overlapping = [&](const auto& kept) {
            if (detection.kind != kept.kind || detection.camera == kept.camera) return false;
            const float left = std::max(detection.box.x, kept.box.x);
            const float top = std::max(detection.box.y, kept.box.y);
            const float right = std::min(detection.box.x + detection.box.w, kept.box.x + kept.box.w);
            const float bottom = std::min(detection.box.y + detection.box.h, kept.box.y + kept.box.h);
            const float intersection = std::max(0.0F, right - left) * std::max(0.0F, bottom - top);
            const float area_a = detection.box.w * detection.box.h;
            const float area_b = kept.box.w * kept.box.h;
            return intersection / (area_a + area_b - intersection) > 0.5F;
        };
        if (std::ranges::none_of(unique, overlapping)) unique.push_back(detection);
    }
    return unique;
}

}  // namespace sst::vision

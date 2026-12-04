#pragma once

#include <fmt/format.h>

#include "domain/vision/models/detection-set.hpp"

template <>
struct fmt::formatter<sst::vision::DetectionSet> {
    static constexpr auto parse(fmt::format_parse_context& ctx) { return ctx.begin(); }
    template <typename FormatContext>
    auto format(const sst::vision::DetectionSet& set, FormatContext& ctx) const {
        return fmt::format_to(ctx.out(), "DetectionSet{{pair={}, pts_ns={}, source={}, latency_ns={}, count={}}}",
                              set.pair_id, set.sensor_timestamp_ns, set.source_id,
                              set.inference_latency_ns, set.detections.size());
    }
};

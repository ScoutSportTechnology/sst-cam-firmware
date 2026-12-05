#pragma once

#include <fmt/format.h>

#include "domain/vision/models/formatter/detection-box-fmt.hpp"  // IWYU pragma: keep
#include "domain/vision/models/projected-detection.hpp"

template <>
struct fmt::formatter<sst::vision::ProjectedDetection> {
    static constexpr auto parse(fmt::format_parse_context& ctx) { return ctx.begin(); }

    template <typename FormatContext>
    auto format(const sst::vision::ProjectedDetection& detection, FormatContext& ctx) const {
        return fmt::format_to(ctx.out(),
                              "ProjectedDetection{{camera={}, class={}, box={}, confidence={}}}",
                              detection.camera, static_cast<int>(detection.kind), detection.box,
                              detection.confidence);
    }
};

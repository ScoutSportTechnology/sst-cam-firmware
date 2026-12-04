#pragma once

#include <fmt/format.h>

#include "domain/vision/models/detection.hpp"
#include "domain/vision/models/formatter/detection-box-fmt.hpp"  // IWYU pragma: keep

template <>
struct fmt::formatter<sst::vision::Detection> {
    static constexpr auto parse(fmt::format_parse_context& ctx) { return ctx.begin(); }
    template <typename FormatContext>
    auto format(const sst::vision::Detection& detection, FormatContext& ctx) const {
        return fmt::format_to(ctx.out(), "Detection{{cam={}, class={}, role={}, box={}, confidence={}}}",
                              detection.camera, static_cast<int>(detection.kind),
                              static_cast<int>(detection.role), detection.box,
                              detection.confidence);
    }
};

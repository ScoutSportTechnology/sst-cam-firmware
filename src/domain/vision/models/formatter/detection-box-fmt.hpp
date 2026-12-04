#pragma once

#include <fmt/format.h>

#include "domain/vision/models/detection.hpp"

template <>
struct fmt::formatter<sst::vision::DetectionBox> {
    static constexpr auto parse(fmt::format_parse_context& ctx) { return ctx.begin(); }
    template <typename FormatContext>
    auto format(const sst::vision::DetectionBox& box, FormatContext& ctx) const {
        return fmt::format_to(ctx.out(), "({}, {}, {}, {})", box.x, box.y, box.w, box.h);
    }
};

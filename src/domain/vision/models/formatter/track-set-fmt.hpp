#pragma once

#include <fmt/format.h>

#include "domain/vision/models/track-set.hpp"
#include "domain/vision/models/formatter/detection-box-fmt.hpp"  // IWYU pragma: keep

template <>
struct fmt::formatter<sst::vision::Track> {
    static constexpr auto parse(fmt::format_parse_context& ctx) { return ctx.begin(); }
    template <typename Context>
    auto format(const sst::vision::Track& track, Context& ctx) const {
        return fmt::format_to(ctx.out(), "Track{{id={}, box={}, vx={}, vy={}}}", track.id,
                              track.box, track.vx, track.vy);
    }
};

template <>
struct fmt::formatter<sst::vision::TrackSet> {
    static constexpr auto parse(fmt::format_parse_context& ctx) { return ctx.begin(); }
    template <typename Context>
    auto format(const sst::vision::TrackSet& tracks, Context& ctx) const {
        return fmt::format_to(ctx.out(), "TrackSet{{pair={}, pts={}, persons={}, ball={}}}",
                              tracks.pair_id, tracks.sensor_timestamp_ns, tracks.persons.size(),
                              tracks.ball.has_value());
    }
};

template <>
struct fmt::formatter<sst::vision::VirtualCameraPose> {
    static constexpr auto parse(fmt::format_parse_context& ctx) { return ctx.begin(); }
    template <typename Context>
    auto format(const sst::vision::VirtualCameraPose& pose, Context& ctx) const {
        return fmt::format_to(ctx.out(), "VirtualCameraPose{{x={}, y={}, crop_width={}}}",
                              pose.center_x, pose.center_y, pose.crop_width);
    }
};

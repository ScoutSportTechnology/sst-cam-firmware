#pragma once

#include <cstdint>

#include "domain/vision/models/track-set.hpp"

namespace sst::vision {

class Director {
   public:
    auto Pose(const TrackSet& tracks, std::uint64_t output_timestamp_ns) -> VirtualCameraPose;

   private:
    static constexpr float kDefaultCenterX = 3750;
    static constexpr float kDefaultCenterY = 1080;
    static constexpr float kDefaultCropWidth = 3840;
    VirtualCameraPose pose_{kDefaultCenterX, kDefaultCenterY, kDefaultCropWidth};
    std::uint64_t previous_output_ns_{0};
    std::uint64_t ball_id_{0};
    std::uint64_t ball_first_seen_ns_{0};
    std::uint64_t ball_last_seen_ns_{0};
    bool has_ball_{false};
    bool has_previous_output_{false};
};

}  // namespace sst::vision

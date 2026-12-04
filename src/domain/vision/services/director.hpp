#pragma once

#include <cstdint>

#include "domain/vision/models/track-set.hpp"

namespace sst::vision {

class Director {
   public:
    VirtualCameraPose Pose(const TrackSet& tracks, std::uint64_t output_timestamp_ns);

   private:
    VirtualCameraPose pose_;
    std::uint64_t previous_output_ns_{0};
};

}  // namespace sst::vision

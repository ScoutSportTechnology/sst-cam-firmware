#pragma once

#include <cstdint>

#include "domain/vision/models/track-set.hpp"

namespace sst::vision {

class IDirector {
   public:
    virtual ~IDirector() = default;
    virtual auto Pose(const TrackSet& tracks,
                      std::uint64_t output_timestamp_ns) -> VirtualCameraPose = 0;
    virtual auto Reset() -> void = 0;
};

}  // namespace sst::vision

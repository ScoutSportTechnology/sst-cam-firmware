#pragma once

#include "app/vision/ports/director.hpp"
#include "domain/vision/services/director.hpp"

namespace sst::vision {

class DomainDirector final : public IDirector {
   public:
    auto Pose(const TrackSet& tracks,
              std::uint64_t output_timestamp_ns) -> VirtualCameraPose override {
        return director_.Pose(tracks, output_timestamp_ns);
    }
    auto Reset() -> void override { director_ = Director{}; }

   private:
    Director director_;
};

}  // namespace sst::vision

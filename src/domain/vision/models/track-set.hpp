#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "domain/vision/models/detection.hpp"

namespace sst::vision {

struct Track {
    std::uint64_t id{0};
    DetectionClass kind{DetectionClass::kPerson};
    DetectionBox box;
    float vx{0};  // panorama pixels per second
    float vy{0};
    float confidence{0};
};

struct TrackSet {
    std::uint64_t pair_id{0};
    std::uint64_t sensor_timestamp_ns{0};
    std::vector<Track> persons;
    std::optional<Track> ball;
};

struct VirtualCameraPose {
    float center_x{3750};
    float center_y{1080};
    float crop_width{3840};
};

}  // namespace sst::vision

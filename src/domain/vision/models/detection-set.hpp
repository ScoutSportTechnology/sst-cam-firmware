#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "domain/vision/models/detection.hpp"

namespace sst::vision {

struct DetectionSet {
    std::uint64_t pair_id{0};
    std::uint64_t sensor_timestamp_ns{0};
    std::string source_id;
    std::uint64_t inference_latency_ns{0};
    std::vector<Detection> detections;
};

}  // namespace sst::vision

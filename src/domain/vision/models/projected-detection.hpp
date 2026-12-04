#pragma once

#include "domain/vision/models/detection.hpp"

namespace sst::vision {

// Coordinates in the uncalibrated 7500x2160 split-panorama estimate.
struct ProjectedDetection {
    std::uint16_t camera{0};
    DetectionClass kind{DetectionClass::kPerson};
    DetectionRole role{DetectionRole::kUnknown};
    DetectionBox box;
    float confidence{0};
};

}  // namespace sst::vision

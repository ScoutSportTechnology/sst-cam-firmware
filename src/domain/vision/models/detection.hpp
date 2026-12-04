#pragma once

#include <cstdint>

namespace sst::vision {

enum class DetectionClass : std::uint8_t { kPerson, kBall };
enum class DetectionRole : std::uint8_t { kUnknown, kPlayer, kGoalkeeper, kReferee };

struct DetectionBox {
    float x{0};
    float y{0};
    float w{0};
    float h{0};
};

struct Detection {
    std::uint16_t camera{0};
    DetectionClass kind{DetectionClass::kPerson};
    DetectionRole role{DetectionRole::kUnknown};
    DetectionBox box;
    float confidence{0};
};

}  // namespace sst::vision

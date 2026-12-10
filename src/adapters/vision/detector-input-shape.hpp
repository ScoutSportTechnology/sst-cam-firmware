#pragma once

#include <array>
#include <cstdint>
#include <stdexcept>

namespace sst::vision {

inline constexpr std::int64_t kDetectorInput512 = 512;
inline constexpr std::int64_t kDetectorInput640 = 640;

[[nodiscard]] inline auto DetectorInputSide(const std::array<std::int64_t, 4>& dims) -> int {
    if (dims[0] != 2 || dims[1] != 3 || dims[2] != dims[3] ||
        (dims[2] != kDetectorInput512 && dims[2] != kDetectorInput640)) {
        throw std::invalid_argument("TensorRT input must be static [2,3,512,512] or [2,3,640,640]");
    }
    return static_cast<int>(dims[2]);
}

}  // namespace sst::vision

#pragma once

#include <memory>
#include <string>

#include "app/vision/ports/detector.hpp"

namespace sst::vision {
auto LoadTensorRtDetector(const std::string& engine_path) -> std::shared_ptr<IDetector>;
}  // namespace sst::vision

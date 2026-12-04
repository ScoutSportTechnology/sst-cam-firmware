#pragma once

#include <memory>
#include <ostream>
#include <string>

#include "app/vision/ports/detector.hpp"

namespace sst::vision {
// Run a known-positive still through the same detector used by the live diagnostic.
auto RunDetectorStill(const std::string& engine_path, const std::string& image_path,
                      std::ostream& output) -> int;
}  // namespace sst::vision

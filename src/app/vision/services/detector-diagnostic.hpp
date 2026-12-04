#pragma once

#include <chrono>
#include <memory>
#include <ostream>

#include "adapters/capture/frame/argus/direct-capture.hpp"
#include "app/vision/ports/detector.hpp"

namespace sst::vision {
auto RunDetectorDiagnostic(std::shared_ptr<sst::capture::argus::Hardware> hardware,
                           IDetector& detector, std::chrono::steady_clock::duration duration,
                           std::ostream& output) -> int;
}  // namespace sst::vision

#pragma once

#include <chrono>
#include <filesystem>
#include <memory>
#include <ostream>

#include "adapters/capture/frame/argus/direct-capture.hpp"
#include "app/vision/ports/detector.hpp"

namespace sst::vision {

// Operator-only capture: one Argus owner sends paired GPU surfaces to the detector
// and the chosen camera to the ordinary postprocessor and continuous MP4 recorder.
auto RunHilRecording(std::shared_ptr<sst::capture::argus::Hardware> hardware, IDetector& detector,
                     std::chrono::steady_clock::duration duration,
                     const std::filesystem::path& output_mp4, std::ostream& output) -> int;

}  // namespace sst::vision

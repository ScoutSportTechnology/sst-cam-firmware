#pragma once

#include <chrono>
#include <optional>

#include "domain/pipeline/services/frame-pair-synchronizer.hpp"

namespace sst::capture {

class IPairedCapture {
   public:
    virtual ~IPairedCapture() = default;
    virtual auto Start() -> void = 0;
    virtual auto Stop() -> void = 0;
    // True only when a fresh camera sample was accepted.
    virtual auto Poll(int camera) -> bool = 0;
    virtual auto Reset(int camera) -> void = 0;
    virtual auto PopDue(std::chrono::nanoseconds now, std::chrono::nanoseconds delay)
        -> std::optional<sst::pipeline::FramePair> = 0;
};

}  // namespace sst::capture

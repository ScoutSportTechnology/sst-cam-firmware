#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include "app/buffer/ports/frame-sink.hpp"
#include "app/capture/ports/paired-capture.hpp"
#include "app/overlay/ports/overlay-frame-source.hpp"
#include "app/pipeline/ports/live-pipeline.hpp"
#include "app/pipeline/ports/virtual-camera-renderer.hpp"
#include "app/vision/ports/detector.hpp"
#include "app/vision/ports/director.hpp"
#include "app/vision/ports/tracker.hpp"
#include "app/vision/services/detector-runner.hpp"
#include "domain/vision/models/track-set.hpp"

namespace sst::pipeline {

class VisionLivePipeline final : public ILivePipeline {
   public:
    VisionLivePipeline(sst::capture::IPairedCapture& capture, sst::vision::IDetector& detector,
                       sst::vision::ITracker& tracker, sst::vision::IDirector& director,
                       IVirtualCameraRenderer& renderer, sst::buffer::IFrameSink& record_sink,
                       sst::buffer::IFrameSink& stream_sink,
                       sst::overlay::IOverlayFrameSource* overlay_source = nullptr,
                       std::function<void()> on_camera_failure = {},
                       std::chrono::milliseconds capture_stall_timeout = std::chrono::seconds(2));
    ~VisionLivePipeline() override;
    auto Start() -> bool override;
    auto Stop() -> void override;
    [[nodiscard]] auto IsRunning() const -> bool override { return running_; }
    [[nodiscard]] auto CameraHealth(std::size_t index) const
        -> std::optional<sst_cam::CameraHealth> override;
    [[nodiscard]] auto GrabLatest() -> std::optional<sst::capture::Frame> override;

   private:
    auto Run() -> void;
    auto OnDetections(const sst::vision::DetectionSet& result) -> void;
    struct CallbackGate {
        std::mutex mutex;
        VisionLivePipeline* owner{nullptr};
    };
    std::shared_ptr<CallbackGate> callback_gate_;
    sst::capture::IPairedCapture& capture_;
    sst::vision::IDetector& detector_;
    sst::vision::ITracker& tracker_;
    sst::vision::IDirector& director_;
    IVirtualCameraRenderer& renderer_;
    sst::buffer::IFrameSink& record_sink_;
    sst::buffer::IFrameSink& stream_sink_;
    sst::overlay::IOverlayFrameSource* overlay_source_;
    std::function<void()> on_camera_failure_;
    std::chrono::milliseconds capture_stall_timeout_;
    std::array<std::chrono::steady_clock::time_point, 2> last_sample_{};
    std::chrono::steady_clock::time_point last_pair_time_;
    std::optional<std::chrono::steady_clock::time_point> stall_since_;
    int consecutive_render_failures_{0};
    std::atomic<bool> running_{false};
    std::atomic<bool> detector_failed_{false};
    std::array<std::atomic<sst_cam::CameraHealth>, 2> health_{};
    std::thread worker_;
    std::unique_ptr<sst::vision::DetectorRunner> runner_;
    mutable std::mutex mutex_;
    std::optional<sst::capture::Frame> latest_;
    sst::vision::TrackSet tracks_;
    std::uint64_t last_pair_id_{0};
    std::uint64_t last_detection_id_{0};
    std::uint64_t last_detection_pts_{0};
    std::uint64_t latest_pair_pts_{0};
    std::deque<std::pair<std::uint64_t, std::uint64_t>> submitted_;
};

}  // namespace sst::pipeline

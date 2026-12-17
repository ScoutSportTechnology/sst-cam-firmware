#include "app/pipeline/services/vision-live/vision-live-pipeline.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <exception>
#include <stdexcept>
#include <utility>

#include "domain/overlay/services/frame-compositor.hpp"

namespace sst::pipeline {

VisionLivePipeline::VisionLivePipeline(
    sst::capture::IPairedCapture& capture, sst::vision::IDetector& detector,
    sst::vision::ITracker& tracker, sst::vision::IDirector& director,
    IVirtualCameraRenderer& renderer,
    // NOLINTBEGIN(bugprone-easily-swappable-parameters) // floor-ok: clean record vs stream
    sst::buffer::IFrameSink& record_sink, sst::buffer::IFrameSink& stream_sink,
    // NOLINTEND(bugprone-easily-swappable-parameters)
    sst::overlay::IOverlayFrameSource* overlay_source, std::function<void()> on_camera_failure,
    std::chrono::milliseconds capture_stall_timeout)
    : capture_(capture),
      detector_(detector),
      tracker_(tracker),
      director_(director),
      renderer_(renderer),
      record_sink_(record_sink),
      stream_sink_(stream_sink),
      overlay_source_(overlay_source),
      on_camera_failure_(std::move(on_camera_failure)),
      capture_stall_timeout_(capture_stall_timeout) {
    for (auto& health : health_) {
        health = sst_cam::CAMERA_HEALTH_UNKNOWN;
    }
}

VisionLivePipeline::~VisionLivePipeline() { Stop(); }

auto VisionLivePipeline::Start() -> bool {
    if (running_) {
        return true;
    }
    if (worker_.joinable()) {
        Stop();
    }
    try {
        capture_.Start();
        last_sample_.fill(std::chrono::steady_clock::now());
        last_pair_time_ = last_sample_[0];
        stall_since_.reset();
        consecutive_render_failures_ = 0;
        for (auto& health : health_) {
            health = sst_cam::CAMERA_HEALTH_UNKNOWN;
        }
        {
            std::lock_guard lock(mutex_);
            tracks_ = {};
            latest_.reset();
            last_pair_id_ = last_detection_id_ = last_detection_pts_ = latest_pair_pts_ = 0;
            tracker_.Reset();
            director_.Reset();
            submitted_.clear();
        }
        detector_failed_ = false;
        callback_gate_ = std::make_shared<CallbackGate>();
        callback_gate_->owner = this;
        detector_.SetResults([gate = callback_gate_](const auto& result) {
            std::lock_guard lock(gate->mutex);
            if (gate->owner != nullptr) {
                gate->owner->OnDetections(result);
            }
        });
        runner_ = std::make_unique<sst::vision::DetectorRunner>(
            detector_, true, [this](std::uint64_t pair_id) {
                {
                    std::lock_guard lock(mutex_);
                    const auto rejected = std::find_if(
                        submitted_.begin(), submitted_.end(),
                        [pair_id](const auto& entry) { return entry.first == pair_id; });
                    if (rejected != submitted_.end()) {
                        submitted_.erase(rejected);
                    }
                }
                detector_failed_ = true;
            });
        running_ = true;
        worker_ = std::thread([this] { Run(); });
        return true;
    } catch (const std::exception& error) {
        spdlog::error("VisionLivePipeline: startup failed: {}", error.what());
        running_ = false;
        if (worker_.joinable()) {
            worker_.join();
        }
        runner_.reset();
        if (callback_gate_) {
            std::lock_guard lock(callback_gate_->mutex);
            callback_gate_->owner = nullptr;
        }
        detector_.SetResults({});
        callback_gate_.reset();
        capture_.Stop();
        for (auto& health : health_) {
            health = sst_cam::CAMERA_HEALTH_DOWN;
        }
        return false;
    }
}

auto VisionLivePipeline::Stop() -> void {
    running_ = false;
    if (worker_.joinable()) {
        worker_.join();
    }
    runner_.reset();  // Drain the inference worker before removing its callback.
    if (callback_gate_) {
        std::lock_guard lock(callback_gate_->mutex);
        callback_gate_->owner = nullptr;
    }
    detector_.SetResults({});
    callback_gate_.reset();
    {
        std::lock_guard lock(mutex_);
        tracks_ = {};
        tracker_.Reset();
        director_.Reset();
        submitted_.clear();
    }
    capture_.Stop();
}

auto VisionLivePipeline::CameraHealth(std::size_t index) const
    -> std::optional<sst_cam::CameraHealth> {
    if (index >= health_.size()) {
        return std::nullopt;
    }
    return health_[index].load();
}

auto VisionLivePipeline::GrabLatest() -> std::optional<sst::capture::Frame> {
    std::lock_guard lock(mutex_);
    return latest_;
}

auto VisionLivePipeline::OnDetections(const sst::vision::DetectionSet& result) -> void {
    std::lock_guard lock(mutex_);
    if (!running_ || result.pair_id <= last_detection_id_ || result.pair_id > last_pair_id_ ||
        (last_detection_id_ != 0 && result.sensor_timestamp_ns <= last_detection_pts_) ||
        result.sensor_timestamp_ns > latest_pair_pts_) {
        return;
    }
    const auto accepted = std::find(submitted_.begin(), submitted_.end(),
                                    std::pair{result.pair_id, result.sensor_timestamp_ns});
    if (accepted == submitted_.end()) {
        return;
    }
    tracks_ = tracker_.Update(result);
    submitted_.erase(submitted_.begin(), std::next(accepted));
    last_detection_id_ = result.pair_id;
    last_detection_pts_ = result.sensor_timestamp_ns;
}

// NOLINTNEXTLINE(readability-function-cognitive-complexity)
auto VisionLivePipeline::Run() -> void {
    while (running_) {
        try {
            if (detector_failed_) {
                throw std::runtime_error("detector rejected inference");
            }
            for (int camera = 0; camera < 2; ++camera) {
                if (capture_.Poll(camera)) {
                    last_sample_[camera] = std::chrono::steady_clock::now();
                }
            }
            const auto clock_now = std::chrono::steady_clock::now();
            bool stalled = false;
            bool newly_stalled = false;
            for (std::size_t camera = 0; camera < health_.size(); ++camera) {
                if (clock_now - last_sample_[camera] >= capture_stall_timeout_) {
                    if (health_[camera] != sst_cam::CAMERA_HEALTH_RECOVERING) {
                        spdlog::warn("VisionLivePipeline: camera {} stalled", camera);
                        newly_stalled = true;
                    }
                    health_[camera] = sst_cam::CAMERA_HEALTH_RECOVERING;
                    stalled = true;
                }
            }
            if (newly_stalled) {
                capture_.Reset(0);
                runner_->Reset();
                std::lock_guard lock(mutex_);
                tracks_ = {};
                last_detection_id_ = last_detection_pts_ = latest_pair_pts_ = 0;
                tracker_.Reset();
                director_.Reset();
                submitted_.clear();
            }
            if (!stalled && !stall_since_ &&
                clock_now - last_pair_time_ >= capture_stall_timeout_) {
                spdlog::warn("VisionLivePipeline: synchronized pair stalled");
                capture_.Reset(0);
                runner_->Reset();
                std::lock_guard lock(mutex_);
                tracks_ = {};
                last_detection_id_ = last_detection_pts_ = latest_pair_pts_ = 0;
                tracker_.Reset();
                director_.Reset();
                submitted_.clear();
                stalled = true;
                for (auto& health : health_) {
                    health = sst_cam::CAMERA_HEALTH_RECOVERING;
                }
            }
            if (stall_since_ && !stalled) {
                for (auto& health : health_) {
                    health = sst_cam::CAMERA_HEALTH_RECOVERING;
                }
            }
            if (stalled || stall_since_) {
                if (!stall_since_) {
                    stall_since_ = clock_now;
                } else if (clock_now - *stall_since_ >= capture_stall_timeout_) {
                    throw std::runtime_error("camera pair did not recover from stall");
                }
                if (stalled) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    continue;
                }
            }
            const auto now =
                std::chrono::duration_cast<std::chrono::nanoseconds>(clock_now.time_since_epoch());
            auto maybe_pair = capture_.PopDue(now, std::chrono::nanoseconds::zero());
            if (!maybe_pair) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
            auto pair = std::move(*maybe_pair);
            sst::vision::VirtualCameraPose pose;
            {
                std::lock_guard lock(mutex_);
                const auto pts = static_cast<std::uint64_t>(pair.pts.count());
                if (pair.discontinuity) {
                    tracks_ = {};
                    last_detection_id_ = last_detection_pts_ = latest_pair_pts_ = 0;
                    tracker_.Reset();
                    director_.Reset();
                    submitted_.clear();
                    runner_->Reset();
                }
                if (latest_pair_pts_ != 0 && pts <= latest_pair_pts_) {
                    continue;
                }
                ++last_pair_id_;
                latest_pair_pts_ = pts;
                pose = director_.Pose(tracks_, pts);
                // The runner retains at most one borrowed pair for inference; render
                // while this pair still owns both surfaces.
                runner_->Offer(last_pair_id_, pair,
                               [&] { submitted_.emplace_back(last_pair_id_, pts); });
                // An accepted inference that never calls back must not grow this queue forever.
                constexpr std::size_t kMaxOutstandingInferences = 64;
                if (submitted_.size() > kMaxOutstandingInferences) {
                    detector_failed_ = true;
                }
            }
            last_pair_time_ = clock_now;
            stall_since_.reset();
            for (auto& health : health_) {
                if (health == sst_cam::CAMERA_HEALTH_UNKNOWN) {
                    health = sst_cam::CAMERA_HEALTH_RECOVERING;
                }
            }
            if (detector_failed_) {
                throw std::runtime_error("detector rejected inference");
            }
            auto final_frame = renderer_.Render(pair, pose);
            if (!final_frame) {
                constexpr int kMaxConsecutiveRenderFailures = 4;
                if (++consecutive_render_failures_ >= kMaxConsecutiveRenderFailures) {
                    throw std::runtime_error("camera pair could not be rendered");
                }
                for (auto& health : health_) {
                    health = sst_cam::CAMERA_HEALTH_RECOVERING;
                }
                continue;
            }
            consecutive_render_failures_ = 0;
            record_sink_.Push(*final_frame);
            auto stream_frame = *final_frame;
            if (overlay_source_ != nullptr) {
                if (auto overlay = overlay_source_->LatestOverlay()) {
                    if (auto composite = sst::overlay::CompositeOverlay(stream_frame, *overlay)) {
                        stream_frame = std::move(*composite);
                    }
                }
            }
            {
                std::lock_guard lock(mutex_);
                latest_ = stream_frame;
            }
            stream_sink_.Push(stream_frame);
            for (auto& health : health_) {
                health = sst_cam::CAMERA_HEALTH_OK;
            }
        } catch (const std::exception& error) {
            spdlog::error("VisionLivePipeline: capture or render failed: {}", error.what());
            for (auto& health : health_) {
                health = sst_cam::CAMERA_HEALTH_DOWN;
            }
            running_ = false;
            try {
                capture_.Stop();
            } catch (const std::exception& cleanup_error) {
                spdlog::error("VisionLivePipeline: capture cleanup failed: {}",
                              cleanup_error.what());
            }
            if (on_camera_failure_) {
                try {
                    on_camera_failure_();
                } catch (const std::exception& cleanup_error) {
                    spdlog::error("VisionLivePipeline: session cleanup failed: {}",
                                  cleanup_error.what());
                }
            }
        }
    }
}

}  // namespace sst::pipeline

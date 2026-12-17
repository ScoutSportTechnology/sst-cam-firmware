#include "app/vision/services/detector-runner.hpp"

#include <spdlog/spdlog.h>

#include <chrono>
#include <utility>

namespace sst::vision {

DetectorRunner::DetectorRunner(IDetector& detector, bool deployment_gate,
                               std::function<void(std::uint64_t)> on_failure)
    : detector_(detector), deployment_gate_(deployment_gate), on_failure_(std::move(on_failure)) {
    if (deployment_gate_) {
        worker_ = std::thread([this] { Work(); });
    }
}

DetectorRunner::~DetectorRunner() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    ready_.notify_one();
    if (worker_.joinable()) {
        worker_.join();
    }
}

auto DetectorRunner::Offer(std::uint64_t pair_id, const sst::pipeline::FramePair& pair,
                           const std::function<void()>& on_accepted) -> void {
    if (!deployment_gate_) {
        return;
    }
    // Allow capture timestamp jitter while still selecting every other 30 fps pair.
    constexpr auto kInterval = std::chrono::milliseconds(60);
    std::lock_guard lock(mutex_);
    if (busy_ || pending_ || stopping_ || (last_submission_ && pair.pts <= *last_submission_) ||
        (last_submission_ && pair.pts - *last_submission_ < kInterval)) {
        ++skipped_;
        return;
    }
    // Register before waking the worker, which may invoke the callback synchronously.
    if (on_accepted) {
        on_accepted();
    }
    last_submission_ = pair.pts;
    // The runner owns the accepted pair until inference finishes on its separate worker.
    pending_.emplace(pair_id, pair);
    ready_.notify_one();
}

auto DetectorRunner::Reset() -> void {
    std::lock_guard lock(mutex_);
    pending_.reset();
    last_submission_.reset();
}

auto DetectorRunner::Skipped() const -> std::uint64_t {
    std::lock_guard lock(mutex_);
    return skipped_ + detector_.Skipped();
}

auto DetectorRunner::Work() -> void {
    while (true) {
        std::unique_lock lock(mutex_);
        ready_.wait(lock, [this] { return stopping_ || pending_.has_value(); });
        if (stopping_ && !pending_) {
            return;
        }
        if (!pending_) {
            continue;
        }
        auto task = std::move(*pending_);
        pending_.reset();
        busy_ = true;
        lock.unlock();
        bool accepted = false;
        try {
            accepted = detector_.Submit(task.first, task.second);
        } catch (const std::exception& error) {
            spdlog::error("DetectorRunner: inference {} failed: {}", task.first, error.what());
        } catch (...) {
            spdlog::error("DetectorRunner: inference {} failed with an unknown error", task.first);
        }
        if (!accepted) {
            lock.lock();
            ++skipped_;
            busy_ = false;
            lock.unlock();
            if (on_failure_) {
                on_failure_(task.first);
            }
            continue;
        }
        lock.lock();
        busy_ = false;
    }
}

}  // namespace sst::vision

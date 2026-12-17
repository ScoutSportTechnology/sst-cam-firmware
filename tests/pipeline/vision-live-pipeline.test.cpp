#include "app/pipeline/services/vision-live/vision-live-pipeline.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>

#include "adapters/capture/frame/argus/direct-capture.hpp"
#include "adapters/processing/opencv/cpu-virtual-camera-renderer.hpp"
#include "adapters/processing/opencv/opencv-postprocessor.hpp"
#include "adapters/vision/domain-director.hpp"
#include "adapters/vision/domain-tracker.hpp"
#include "adapters/vision/rig-estimate-geometry.hpp"
#include "app/control/ports/system-stats.hpp"
#include "app/control/services/handlers/device.handler.hpp"
#include "app/control/services/live-camera-health.hpp"
#include "app/control/services/startup-preflight.hpp"

namespace sst::pipeline {
namespace {
using namespace std::chrono_literals;
// NOLINTBEGIN(readability-magic-numbers)
class PairHardware : public sst::capture::argus::Hardware {
   public:
    struct Pixels {
        std::vector<std::uint8_t> bytes;
        explicit Pixels(std::uint8_t luma)
            : bytes(static_cast<std::size_t>(3840) * 2160 * 3 / 2, 128) {
            std::fill_n(bytes.begin(), static_cast<std::size_t>(3840) * 2160, luma);
        }
    };
    std::array<Pixels, 2> pixels{Pixels(60), Pixels(200)};
    auto Pattern() -> void {
        for (auto& camera : pixels) {
            for (int row = 0; row < 2160; ++row) {
                for (int column = 0; column < 3840; ++column) {
                    camera.bytes[static_cast<std::size_t>(row) * 3840 + column] =
                        static_cast<std::uint8_t>(camera.bytes[0] + column / 128);
                }
            }
        }
    }
    std::mutex mutex;
    std::array<std::deque<std::uint64_t>, 2> timestamps;
    int opened = 0;
    bool fail_acquire = false;
    std::array<std::uint32_t, 2> request_ids{};
    auto Modes(int /*camera*/) -> std::vector<std::uint64_t> override { return {33'333'334}; }
    auto Open(int /*camera*/, const sst::capture::argus::Settings& /*settings*/) -> void override {
        ++opened;
    }
    auto Acquire(int camera) -> std::optional<sst::capture::argus::Sample> override {
        std::lock_guard lock(mutex);
        if (fail_acquire) {
            throw std::runtime_error("camera acquisition failed");
        }
        auto& queue = timestamps[static_cast<std::size_t>(camera)];
        if (queue.empty()) {
            return std::nullopt;
        }
        const auto stamp = queue.front();
        queue.pop_front();
        ++request_ids[static_cast<std::size_t>(camera)];
        auto& bytes = pixels[static_cast<std::size_t>(camera)].bytes;
        return sst::capture::argus::Sample{
            .slot = 0,
            .timestamp_ns = stamp,
            .luma_plane = bytes.data(),
            .chroma_plane = bytes.data() + static_cast<std::size_t>(3840) * 2160,
            .luma_pitch = 3840,
            .chroma_pitch = 3840,
            .luma = 0.45F};
    }
    auto Release(std::pair<int, int> /*camera_slot*/) -> void override {}
    auto Apply(int /*camera*/, const sst::capture::argus::Controls& /*controls*/) -> void override {
    }
    auto Close(int /*camera*/) -> void override {}
    auto RequestId(int camera) -> std::uint32_t override {
        return request_ids[static_cast<std::size_t>(camera)];
    }
    auto Feed(std::uint64_t time) -> void {
        std::lock_guard lock(mutex);
        timestamps[0].push_back(time);
        timestamps[1].push_back(time + 1'000'000);
    }
    auto FailAcquire() -> void {
        std::lock_guard lock(mutex);
        fail_acquire = true;
    }
    auto FeedCameraZero(std::uint64_t time) -> void {
        std::lock_guard lock(mutex);
        timestamps[0].push_back(time);
    }
    auto FeedSkewed(std::uint64_t time) -> void {
        std::lock_guard lock(mutex);
        timestamps[0].push_back(time);
        timestamps[1].push_back(time + 50'000'000);
    }
};

class RecordingRenderer final : public IVirtualCameraRenderer {
   public:
    explicit RecordingRenderer(IVirtualCameraRenderer& renderer) : renderer_(renderer) {}
    std::vector<sst::vision::VirtualCameraPose> poses;
    auto Render(const FramePair& pair, const sst::vision::VirtualCameraPose& pose)
        -> std::optional<sst::capture::Frame> override {
        poses.push_back(pose);
        return renderer_.Render(pair, pose);
    }

   private:
    IVirtualCameraRenderer& renderer_;
};

class CollectSink final : public sst::buffer::IFrameSink {
   public:
    std::mutex mutex;
    std::condition_variable ready;
    std::vector<std::uint8_t> first_pixels;
    std::vector<std::chrono::steady_clock::time_point> captured_at;
    auto Push(const sst::capture::Frame& frame) -> void override {
        std::lock_guard lock(mutex);
        first_pixels.push_back(frame.planes[0].data[0]);
        captured_at.push_back(frame.captured_at);
        ready.notify_all();
    }
    auto WaitFor(std::size_t count) -> bool {
        std::unique_lock lock(mutex);
        return ready.wait_for(lock, 5s, [&] { return first_pixels.size() >= count; });
    }
};

class SolidOverlay final : public sst::overlay::IOverlayFrameSource {
   public:
    [[nodiscard]] auto LatestOverlay() const -> std::optional<sst::overlay::RgbaImage> override {
        return sst::overlay::RgbaImage{4, 2, 16, std::vector<std::uint8_t>(32, 255)};
    }
};

class PairDetector : public sst::vision::IDetector {
   public:
    std::mutex mutex;
    Results callback;
    std::vector<sst::vision::DetectionSet> submitted;
    std::condition_variable ready;
    auto Submit(std::uint64_t pair_id, const FramePair& pair) -> bool override {
        std::lock_guard lock(mutex);
        submitted.push_back({pair_id,
                             static_cast<std::uint64_t>(pair.pts.count()),
                             "fixture",
                             0,
                             {{1,
                               sst::vision::DetectionClass::kPerson,
                               sst::vision::DetectionRole::kPlayer,
                               {2200, 900, 80, 160},
                               0.9F}}});
        ready.notify_all();
        return true;
    }
    auto Deliver(std::size_t index) -> void {
        sst::vision::DetectionSet detections;
        {
            std::lock_guard lock(mutex);
            detections = submitted.at(index);
        }
        DeliverResult(detections);
    }
    auto DeliverResult(const sst::vision::DetectionSet& detections) -> void {
        Results result;
        {
            std::lock_guard lock(mutex);
            result = callback;
        }
        if (result) {
            result(detections);
        }
    }
    [[nodiscard]] auto Submitted(std::size_t index) -> sst::vision::DetectionSet {
        std::lock_guard lock(mutex);
        return submitted.at(index);
    }
    [[nodiscard]] auto SavedCallback() -> Results {
        std::lock_guard lock(mutex);
        return callback;
    }
    auto WaitFor(std::size_t count) -> bool {
        std::unique_lock lock(mutex);
        return ready.wait_for(lock, 5s, [&] { return submitted.size() >= count; });
    }
    [[nodiscard]] auto Skipped() const -> std::uint64_t override { return 0; }
    auto SetResults(Results results) -> void override {
        std::lock_guard lock(mutex);
        callback = std::move(results);
    }
};

auto CopyCpu(const sst::capture::VideoSurface& surface) -> sst::capture::Frame {
    const auto count = static_cast<std::size_t>(3840) * 2160;
    auto owned = std::make_shared<std::vector<std::uint8_t>>(count * 3 / 2);
    std::copy_n(static_cast<const std::uint8_t*>(surface.luma), count, owned->data());
    std::copy_n(static_cast<const std::uint8_t*>(surface.chroma), count / 2, owned->data() + count);
    sst::capture::Frame result;
    result.geometry = surface.geometry;
    result.planes = {{3840, owned->data(), count}, {3840, owned->data() + count, count / 2}};
    result.owner = owned;
    return result;
}

TEST(VisionLivePipeline, SendsPairedPoseRenderToExistingCleanAndStreamSinks) {
    auto hardware = std::make_shared<PairHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    CollectSink record;
    CollectSink stream;
    VisionLivePipeline pipeline(capture, detector, tracker, director, renderer, record, stream);
    EXPECT_FALSE(pipeline.GrabLatest());
    ASSERT_TRUE(pipeline.Start());
    EXPECT_TRUE(stream.first_pixels.empty());
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
    for (std::int64_t index = 0; index < 3; ++index) {
        hardware->Feed(static_cast<std::uint64_t>(now + index * 66'666'667));
    }
    EXPECT_TRUE(stream.WaitFor(1));
    pipeline.Stop();
    const auto snapshot = pipeline.GrabLatest();
    ASSERT_TRUE(snapshot);
    EXPECT_EQ(record.first_pixels, stream.first_pixels);
    EXPECT_EQ(snapshot.value_or(sst::capture::Frame{}).planes[0].data[0],
              stream.first_pixels.back());
    EXPECT_EQ(pipeline.CameraHealth(0), sst_cam::CAMERA_HEALTH_OK);
    EXPECT_EQ(pipeline.CameraHealth(1), sst_cam::CAMERA_HEALTH_OK);
    EXPECT_FALSE(pipeline.IsRunning());
}

TEST(VisionLivePipeline, PairedDetectionsSteerBothCamerasAndKeepRecordingClean) {
    auto hardware = std::make_shared<PairHardware>();
    hardware->Pattern();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    RecordingRenderer observed(renderer);
    CollectSink record;
    CollectSink stream;
    SolidOverlay overlay;
    VisionLivePipeline pipeline(capture, detector, tracker, director, observed, record, stream,
                                &overlay);
    ASSERT_TRUE(pipeline.Start());
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
    for (std::int64_t index = 0; index < 32; ++index) {
        hardware->Feed(static_cast<std::uint64_t>(now + index * 100'000'000));
        ASSERT_TRUE(stream.WaitFor(static_cast<std::size_t>(index + 1)));
        ASSERT_TRUE(detector.WaitFor(static_cast<std::size_t>(index + 1)));
        auto result = detector.Submitted(static_cast<std::size_t>(index));
        if (index >= 3) {
            result.detections.front().camera = 1;
            result.detections.front().box.x = index < 7 ? 200 : 2800;
        } else {
            result.detections.front().box.x = 200;
        }
        result.detections.push_back(
            {1,
             sst::vision::DetectionClass::kBall,
             sst::vision::DetectionRole::kUnknown,
             {static_cast<float>(index < 3 ? 200 : 200 + (index - 3) * 80), 900, 24, 24},
             0.9F});
        detector.DeliverResult(result);
    }
    pipeline.Stop();
    ASSERT_EQ(record.first_pixels.size(), 32);
    ASSERT_EQ(stream.first_pixels.size(), 32);
    EXPECT_LT(record.first_pixels.front(), 100);
    EXPECT_TRUE(std::any_of(record.first_pixels.begin(), record.first_pixels.end(),
                            [](std::uint8_t pixel) { return pixel >= 180; }));
    EXPECT_LT(observed.poses[5].center_x, observed.poses.back().center_x);
    EXPECT_LT(record.first_pixels[5], record.first_pixels.back());
    EXPECT_LT(*std::min_element(record.first_pixels.begin(), record.first_pixels.end()), 90);
    EXPECT_TRUE(std::is_sorted(record.captured_at.begin(), record.captured_at.end()));
    EXPECT_EQ(record.captured_at.front().time_since_epoch().count(), now);
    EXPECT_EQ(record.captured_at.back().time_since_epoch().count(), now + 31LL * 100'000'000);
    EXPECT_NE(record.first_pixels, stream.first_pixels);
    EXPECT_FALSE(pipeline.IsRunning());
}

TEST(VisionLivePipeline, RejectsStaleAndOutOfOrderResultsWithoutRegressingOutput) {
    auto hardware = std::make_shared<PairHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    CollectSink record;
    CollectSink stream;
    VisionLivePipeline pipeline(capture, detector, tracker, director, renderer, record, stream);
    ASSERT_TRUE(pipeline.Start());
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
    for (std::uint64_t index = 0; index < 3; ++index) {
        hardware->Feed(static_cast<std::uint64_t>(now) + index * 100'000'000);
        ASSERT_TRUE(stream.WaitFor(index + 1));
        ASSERT_TRUE(detector.WaitFor(index + 1));
    }
    const auto latest = detector.Submitted(2);
    detector.DeliverResult(latest);
    detector.Deliver(0);
    detector.Deliver(1);
    auto forged = latest;
    forged.pair_id++;
    forged.detections = {};
    detector.DeliverResult(forged);
    forged = latest;
    forged.sensor_timestamp_ns--;
    detector.DeliverResult(forged);
    hardware->Feed(static_cast<std::uint64_t>(now) + 300'000'000);
    ASSERT_TRUE(stream.WaitFor(4));
    pipeline.Stop();
    EXPECT_EQ(record.first_pixels.size(), 4);
    EXPECT_TRUE(std::is_sorted(record.captured_at.begin(), record.captured_at.end()));
    EXPECT_EQ(record.captured_at.back().time_since_epoch().count(), now + 300'000'000);
    EXPECT_EQ(record.first_pixels, stream.first_pixels);
}

TEST(VisionLivePipeline, ClearsOldDetectionsAfterCaptureDiscontinuity) {
    auto hardware = std::make_shared<PairHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    CollectSink record;
    CollectSink stream;
    VisionLivePipeline pipeline(capture, detector, tracker, director, renderer, record, stream);
    ASSERT_TRUE(pipeline.Start());
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
    hardware->Feed(static_cast<std::uint64_t>(now));
    ASSERT_TRUE(stream.WaitFor(1));
    ASSERT_TRUE(detector.WaitFor(1));
    const auto old_result = detector.Submitted(0);
    // A camera timestamp rollback resets the pair synchronizer's epoch.
    hardware->FeedCameraZero(static_cast<std::uint64_t>(now) - 1);
    hardware->Feed(static_cast<std::uint64_t>(now) + 100'000'000);
    ASSERT_TRUE(stream.WaitFor(2));
    detector.DeliverResult(old_result);
    hardware->Feed(static_cast<std::uint64_t>(now) + 200'000'000);
    ASSERT_TRUE(stream.WaitFor(3));
    pipeline.Stop();
    EXPECT_EQ(record.first_pixels.size(), 3);
    EXPECT_EQ(record.captured_at.back().time_since_epoch().count(), now + 200'000'000);
}

TEST(VisionLivePipeline, RendersLowerTimestampEpochAfterCaptureRestart) {
    auto hardware = std::make_shared<PairHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    CollectSink record;
    CollectSink stream;
    VisionLivePipeline pipeline(capture, detector, tracker, director, renderer, record, stream);
    ASSERT_TRUE(pipeline.Start());
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
    hardware->Feed(static_cast<std::uint64_t>(now));
    ASSERT_TRUE(stream.WaitFor(1));
    hardware->FeedCameraZero(static_cast<std::uint64_t>(now) - 1);
    const auto lower = static_cast<std::uint64_t>(now - 1'000'000'000);
    hardware->Feed(lower);
    ASSERT_TRUE(stream.WaitFor(2));
    pipeline.Stop();
    EXPECT_EQ(record.captured_at.size(), 2);
    EXPECT_EQ(record.captured_at.back().time_since_epoch().count(), lower);
    EXPECT_EQ(pipeline.CameraHealth(0), sst_cam::CAMERA_HEALTH_OK);
}

TEST(VisionLivePipeline, AcceptsDelayedInferenceAfterMoreThanFourOutputPairs) {
    auto hardware = std::make_shared<PairHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    RecordingRenderer observed(renderer);
    CollectSink record;
    CollectSink stream;
    VisionLivePipeline pipeline(capture, detector, tracker, director, observed, record, stream);
    ASSERT_TRUE(pipeline.Start());
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
    for (std::uint64_t index = 0; index < 6; ++index) {
        hardware->Feed(static_cast<std::uint64_t>(now) + index * 100'000'000);
        ASSERT_TRUE(stream.WaitFor(index + 1));
        ASSERT_TRUE(detector.WaitFor(index + 1));
        if (index < 5) {
            detector.Deliver(index);
        }
    }
    for (std::uint64_t index = 6; index < 9; ++index) {
        hardware->Feed(static_cast<std::uint64_t>(now) + index * 100'000'000);
        ASSERT_TRUE(stream.WaitFor(index + 1));
    }
    auto delayed = detector.Submitted(5);
    delayed.detections.front().box.x = 2100;
    detector.DeliverResult(delayed);
    for (std::uint64_t index = 9; index < 13; ++index) {
        hardware->Feed(static_cast<std::uint64_t>(now) + index * 100'000'000);
        ASSERT_TRUE(stream.WaitFor(index + 1));
    }
    pipeline.Stop();
    ASSERT_EQ(observed.poses.size(), 13);
    EXPECT_LT(observed.poses.back().center_x, observed.poses[8].center_x);
}

TEST(VisionLivePipeline, IgnoresSavedInFlightCallbackAfterStop) {
    auto hardware = std::make_shared<PairHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    CollectSink record;
    CollectSink stream;
    VisionLivePipeline pipeline(capture, detector, tracker, director, renderer, record, stream);
    ASSERT_TRUE(pipeline.Start());
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
    hardware->Feed(static_cast<std::uint64_t>(now));
    ASSERT_TRUE(stream.WaitFor(1));
    ASSERT_TRUE(detector.WaitFor(1));
    const auto callback = detector.SavedCallback();
    const auto result = detector.Submitted(0);
    pipeline.Stop();
    const auto delivered = stream.first_pixels.size();
    callback(result);
    pipeline.Stop();
    EXPECT_FALSE(pipeline.IsRunning());
    EXPECT_EQ(stream.first_pixels.size(), delivered);
}

TEST(VisionLivePipeline, MarksStoppedCameraPairRecoveringAndClearsStaleTracks) {
    auto hardware = std::make_shared<PairHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    CollectSink record;
    CollectSink stream;
    VisionLivePipeline pipeline(capture, detector, tracker, director, renderer, record, stream,
                                nullptr, {}, 250ms);
    ASSERT_TRUE(pipeline.Start());
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
    hardware->Feed(static_cast<std::uint64_t>(now));
    ASSERT_TRUE(stream.WaitFor(1));
    ASSERT_TRUE(detector.WaitFor(1));
    hardware->FeedCameraZero(static_cast<std::uint64_t>(now) + 100'000'000);
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (pipeline.CameraHealth(1) != sst_cam::CAMERA_HEALTH_RECOVERING &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(2ms);
    }
    EXPECT_EQ(pipeline.CameraHealth(1), sst_cam::CAMERA_HEALTH_RECOVERING);
    detector.Deliver(0);
    hardware->Feed(static_cast<std::uint64_t>(now) + 300'000'000);
    ASSERT_TRUE(stream.WaitFor(2));
    EXPECT_EQ(pipeline.CameraHealth(0), sst_cam::CAMERA_HEALTH_OK);
    EXPECT_EQ(pipeline.CameraHealth(1), sst_cam::CAMERA_HEALTH_OK);
    pipeline.Stop();
}

TEST(VisionLivePipeline, FailsSessionWhenCameraStallDoesNotRecover) {
    auto hardware = std::make_shared<PairHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    CollectSink record;
    CollectSink stream;
    std::mutex mutex;
    std::condition_variable failure;
    bool failed = false;
    VisionLivePipeline pipeline(
        capture, detector, tracker, director, renderer, record, stream, nullptr,
        [&] {
            std::lock_guard lock(mutex);
            failed = true;
            failure.notify_one();
        },
        60ms);
    ASSERT_TRUE(pipeline.Start());
    {
        std::unique_lock lock(mutex);
        EXPECT_TRUE(failure.wait_for(lock, 2s, [&] { return failed; }));
    }
    EXPECT_FALSE(pipeline.IsRunning());
    EXPECT_EQ(pipeline.CameraHealth(0), sst_cam::CAMERA_HEALTH_DOWN);
    EXPECT_TRUE(record.first_pixels.empty());
    pipeline.Stop();
}

TEST(VisionLivePipeline, FailsSessionWhenFreshSamplesNeverSynchronize) {
    auto hardware = std::make_shared<PairHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    CollectSink record;
    CollectSink stream;
    std::mutex mutex;
    std::condition_variable failure;
    bool failed = false;
    VisionLivePipeline pipeline(
        capture, detector, tracker, director, renderer, record, stream, nullptr,
        [&] {
            std::lock_guard lock(mutex);
            failed = true;
            failure.notify_one();
        },
        60ms);
    ASSERT_TRUE(pipeline.Start());
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
    hardware->Feed(static_cast<std::uint64_t>(now));
    ASSERT_TRUE(stream.WaitFor(1));
    const auto deadline = std::chrono::steady_clock::now() + 500ms;
    std::uint64_t index = 1;
    while (pipeline.IsRunning() && std::chrono::steady_clock::now() < deadline) {
        hardware->FeedSkewed(static_cast<std::uint64_t>(now) + index * 100'000'000);
        ++index;
        std::this_thread::sleep_for(2ms);
    }
    EXPECT_FALSE(pipeline.IsRunning());
    {
        std::lock_guard lock(mutex);
        EXPECT_TRUE(failed);
    }
    EXPECT_EQ(pipeline.CameraHealth(0), sst_cam::CAMERA_HEALTH_DOWN);
    EXPECT_EQ(record.first_pixels.size(), 1);
    pipeline.Stop();
}

TEST(VisionLivePipeline, NotifiesSessionWhenCaptureFailsAfterStart) {
    auto hardware = std::make_shared<PairHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    CollectSink record;
    CollectSink stream;
    std::mutex mutex;
    std::condition_variable failure;
    int failures = 0;
    VisionLivePipeline pipeline(capture, detector, tracker, director, renderer, record, stream,
                                nullptr, [&] {
                                    std::lock_guard lock(mutex);
                                    ++failures;
                                    failure.notify_one();
                                });
    ASSERT_TRUE(pipeline.Start());
    hardware->FailAcquire();
    {
        std::unique_lock lock(mutex);
        ASSERT_TRUE(failure.wait_for(lock, 2s, [&] { return failures == 1; }));
    }
    EXPECT_FALSE(pipeline.IsRunning());
    EXPECT_EQ(pipeline.CameraHealth(0), sst_cam::CAMERA_HEALTH_DOWN);
    pipeline.Stop();
    EXPECT_EQ(failures, 1);
}

TEST(VisionLivePipeline, StaysRecoveringUntilAFrameReachesBothOutputs) {
    class BlockFirstRender final : public IVirtualCameraRenderer {
       public:
        explicit BlockFirstRender(IVirtualCameraRenderer& renderer) : renderer_(renderer) {}
        std::mutex mutex;
        std::condition_variable ready;
        bool entered = false;
        bool release = false;
        auto Render(const FramePair& pair, const sst::vision::VirtualCameraPose& pose)
            -> std::optional<sst::capture::Frame> override {
            std::unique_lock lock(mutex);
            if (!entered) {
                entered = true;
                ready.notify_all();
                ready.wait(lock, [&] { return release; });
                return std::nullopt;
            }
            lock.unlock();
            return renderer_.Render(pair, pose);
        }

       private:
        IVirtualCameraRenderer& renderer_;
    };
    auto hardware = std::make_shared<PairHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer cpu_renderer(postprocessor, 4, 2, CopyCpu);
    BlockFirstRender renderer(cpu_renderer);
    CollectSink record;
    CollectSink stream;
    VisionLivePipeline pipeline(capture, detector, tracker, director, renderer, record, stream);
    ASSERT_TRUE(pipeline.Start());
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
    hardware->Feed(static_cast<std::uint64_t>(now));
    bool entered = false;
    {
        std::unique_lock lock(renderer.mutex);
        entered = renderer.ready.wait_for(lock, 2s, [&] { return renderer.entered; });
    }
    if (entered) {
        EXPECT_EQ(pipeline.CameraHealth(0), sst_cam::CAMERA_HEALTH_RECOVERING);
        EXPECT_EQ(pipeline.CameraHealth(1), sst_cam::CAMERA_HEALTH_RECOVERING);
        EXPECT_TRUE(record.first_pixels.empty());
        EXPECT_TRUE(stream.first_pixels.empty());
    }
    {
        std::lock_guard lock(renderer.mutex);
        renderer.release = true;
        renderer.ready.notify_all();
    }
    ASSERT_TRUE(entered);
    hardware->Feed(static_cast<std::uint64_t>(now) + 100'000'000);
    ASSERT_TRUE(stream.WaitFor(1));
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (pipeline.CameraHealth(0) != sst_cam::CAMERA_HEALTH_OK &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(2ms);
    }
    EXPECT_EQ(pipeline.CameraHealth(0), sst_cam::CAMERA_HEALTH_OK);
    EXPECT_EQ(pipeline.CameraHealth(1), sst_cam::CAMERA_HEALTH_OK);
    pipeline.Stop();
    EXPECT_EQ(record.first_pixels.size(), 1);
    EXPECT_EQ(stream.first_pixels.size(), 1);
}

TEST(VisionLivePipeline, FailsSessionWhenValidPairsCannotRender) {
    class ImmediateDetector final : public PairDetector {
       public:
        auto Submit(std::uint64_t pair_id, const FramePair& pair) -> bool override {
            PairDetector::Submit(pair_id, pair);
            sst::vision::DetectionSet result;
            {
                std::lock_guard lock(mutex);
                result = submitted.back();
            }
            DeliverResult(result);
            return true;
        }
    };
    class DropFrame final : public IVirtualCameraRenderer {
       public:
        auto Render(const FramePair& /*pair*/, const sst::vision::VirtualCameraPose& /*pose*/)
            -> std::optional<sst::capture::Frame> override {
            return std::nullopt;
        }
    } renderer;
    auto hardware = std::make_shared<PairHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    ImmediateDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    CollectSink record;
    CollectSink stream;
    std::mutex mutex;
    std::condition_variable failure;
    bool failed = false;
    VisionLivePipeline pipeline(
        capture, detector, tracker, director, renderer, record, stream, nullptr,
        [&] {
            std::lock_guard lock(mutex);
            failed = true;
            failure.notify_one();
        },
        300ms);
    ASSERT_TRUE(pipeline.Start());
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (pipeline.IsRunning() && std::chrono::steady_clock::now() < deadline) {
        const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                             std::chrono::steady_clock::now().time_since_epoch())
                             .count();
        hardware->Feed(static_cast<std::uint64_t>(now));
        std::this_thread::sleep_for(70ms);
    }
    ASSERT_TRUE(detector.WaitFor(3));
    {
        std::unique_lock lock(mutex);
        EXPECT_TRUE(failure.wait_for(lock, 2s, [&] { return failed; }));
    }
    EXPECT_FALSE(pipeline.IsRunning());
    EXPECT_EQ(pipeline.CameraHealth(0), sst_cam::CAMERA_HEALTH_DOWN);
    EXPECT_EQ(pipeline.CameraHealth(1), sst_cam::CAMERA_HEALTH_DOWN);
    EXPECT_TRUE(record.first_pixels.empty());
    EXPECT_TRUE(stream.first_pixels.empty());
    pipeline.Stop();
}

TEST(VisionLivePipeline, FailsSelectedSessionWhenAcceptedResultsNeverArrive) {
    auto hardware = std::make_shared<PairHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    CollectSink record;
    CollectSink stream;
    std::mutex mutex;
    std::condition_variable failure;
    bool failed = false;
    VisionLivePipeline pipeline(capture, detector, tracker, director, renderer, record, stream,
                                nullptr, [&] {
                                    std::lock_guard lock(mutex);
                                    failed = true;
                                    failure.notify_one();
                                });
    ASSERT_TRUE(pipeline.Start());
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
    for (std::uint64_t index = 0; index <= 64; ++index) {
        hardware->Feed(static_cast<std::uint64_t>(now) + index * 100'000'000);
        ASSERT_TRUE(detector.WaitFor(index + 1));
    }
    {
        std::unique_lock lock(mutex);
        EXPECT_TRUE(failure.wait_for(lock, 2s, [&] { return failed; }));
    }
    EXPECT_FALSE(pipeline.IsRunning());
    EXPECT_EQ(pipeline.CameraHealth(0), sst_cam::CAMERA_HEALTH_DOWN);
    pipeline.Stop();
}

TEST(VisionLivePipeline, FailsSelectedSessionWhenDetectorRejectsOrThrows) {
    class FailingDetector final : public PairDetector {
       public:
        bool throws = false;
        auto Submit(std::uint64_t pair_id, const FramePair& pair) -> bool override {
            PairDetector::Submit(pair_id, pair);
            if (throws) {
                throw std::runtime_error("inference failed");
            }
            return false;
        }
    };
    for (bool throws : {false, true}) {
        auto hardware = std::make_shared<PairHardware>();
        sst::capture::argus::DirectCapture capture(hardware, true);
        FailingDetector detector;
        detector.throws = throws;
        sst::vision::RigEstimateGeometry geometry;
        sst::vision::DomainTracker tracker(geometry);
        sst::vision::DomainDirector director;
        sst::adapters::processing::OpenCvPostprocessor postprocessor(
            {.output_width = 4, .output_height = 2});
        sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
        CollectSink record;
        CollectSink stream;
        std::mutex mutex;
        std::condition_variable failure;
        bool failed = false;
        VisionLivePipeline pipeline(capture, detector, tracker, director, renderer, record, stream,
                                    nullptr, [&] {
                                        std::lock_guard lock(mutex);
                                        failed = true;
                                        failure.notify_one();
                                    });
        ASSERT_TRUE(pipeline.Start());
        const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                             std::chrono::steady_clock::now().time_since_epoch())
                             .count();
        hardware->Feed(static_cast<std::uint64_t>(now));
        ASSERT_TRUE(detector.WaitFor(1));
        {
            std::unique_lock lock(mutex);
            EXPECT_TRUE(failure.wait_for(lock, 2s, [&] { return failed; }));
        }
        EXPECT_FALSE(pipeline.IsRunning());
        EXPECT_EQ(pipeline.CameraHealth(0), sst_cam::CAMERA_HEALTH_DOWN);
        const auto delivered = stream.first_pixels.size();
        hardware->Feed(static_cast<std::uint64_t>(now) + 100'000'000);
        pipeline.Stop();
        EXPECT_EQ(stream.first_pixels.size(), delivered);
    }
}

TEST(VisionLivePipeline, HybridPreflightStartsDirectCaptureAndReportsObservedHealth) {
    auto hardware = std::make_shared<PairHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    CollectSink record;
    CollectSink stream;
    VisionLivePipeline pipeline(capture, detector, tracker, director, renderer, record, stream);
    sst::control::StartupPreflight startup(
        [&] {
            return sst::control::StartupProbes{.camera0 = pipeline.CameraHealth(0).value(),
                                               .camera1 = pipeline.CameraHealth(1).value(),
                                               .gpu = sst_cam::COMPONENT_STATUS_OK,
                                               .wifi = sst_cam::COMPONENT_STATUS_OK,
                                               .ethernet = sst_cam::COMPONENT_STATUS_OK,
                                               .bluetooth = sst_cam::COMPONENT_STATUS_OK,
                                               .storage = sst_cam::COMPONENT_STATUS_OK,
                                               .clock_synced = true};
        },
        {.ble = [] { return true; },
         .network = [] { return true; },
         .http = [] { return true; },
         .pipeline = [&] { return pipeline.Start(); },
         .require_healthy_cameras = false});
    EXPECT_EQ(pipeline.CameraHealth(0), sst_cam::CAMERA_HEALTH_UNKNOWN);
    startup.Poll();
    EXPECT_TRUE(pipeline.IsRunning());
    EXPECT_EQ(hardware->opened, 2);
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
    hardware->Feed(static_cast<std::uint64_t>(now));
    ASSERT_TRUE(stream.WaitFor(1));
    startup.Poll();
    EXPECT_EQ(startup.CameraHealth(0), sst_cam::CAMERA_HEALTH_OK);
    EXPECT_EQ(startup.CameraHealth(1), sst_cam::CAMERA_HEALTH_OK);
    pipeline.Stop();
}

TEST(VisionLivePipeline, HybridTelemetryKeepsFailureAfterPreviouslyHealthyCaptureStops) {
    class Stats final : public sst::control::ISystemStats {
       public:
        [[nodiscard]] auto Read() const -> sst::control::SystemStats override { return {}; }
    } stats;
    auto hardware = std::make_shared<PairHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    CollectSink record;
    CollectSink stream;
    VisionLivePipeline pipeline(capture, detector, tracker, director, renderer, record, stream);
    sst::control::StartupPreflight startup(
        [&] {
            return sst::control::StartupProbes{.camera0 = pipeline.CameraHealth(0).value(),
                                               .camera1 = pipeline.CameraHealth(1).value(),
                                               .gpu = sst_cam::COMPONENT_STATUS_OK,
                                               .wifi = sst_cam::COMPONENT_STATUS_OK,
                                               .ethernet = sst_cam::COMPONENT_STATUS_OK,
                                               .bluetooth = sst_cam::COMPONENT_STATUS_OK,
                                               .storage = sst_cam::COMPONENT_STATUS_OK,
                                               .clock_synced = true};
        },
        {.ble = [] { return true; },
         .network = [] { return true; },
         .http = [] { return true; },
         .pipeline = [&] { return pipeline.Start(); },
         .require_healthy_cameras = false});
    sst::control::DeviceHandler handler({}, stats, {.camera_health = [&](std::uint32_t index) {
                                            return sst::control::LiveCameraHealth(pipeline, startup,
                                                                                  true, index);
                                        }});
    sst_cam::Command command;
    command.mutable_get_telemetry();
    startup.Poll();
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
    hardware->Feed(static_cast<std::uint64_t>(now));
    ASSERT_TRUE(stream.WaitFor(1));
    startup.Poll();
    ASSERT_EQ(startup.CameraHealth(0), sst_cam::CAMERA_HEALTH_OK);
    EXPECT_EQ(handler.Handle(command).telemetry().camera0_health(), sst_cam::CAMERA_HEALTH_OK);

    hardware->FailAcquire();
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (pipeline.IsRunning() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
    }
    ASSERT_FALSE(pipeline.IsRunning());
    ASSERT_EQ(pipeline.CameraHealth(0), sst_cam::CAMERA_HEALTH_DOWN);
    EXPECT_EQ(handler.Handle(command).telemetry().camera0_health(), sst_cam::CAMERA_HEALTH_DOWN);
    EXPECT_EQ(handler.Handle(command).telemetry().camera1_health(), sst_cam::CAMERA_HEALTH_DOWN);
    pipeline.Stop();
}

TEST(VisionLivePipeline, ManualPrestartHealthUsesCameraProbe) {
    auto hardware = std::make_shared<PairHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    CollectSink record;
    CollectSink stream;
    VisionLivePipeline pipeline(capture, detector, tracker, director, renderer, record, stream);
    sst::control::StartupPreflight startup(
        [] {
            return sst::control::StartupProbes{.camera0 = sst_cam::CAMERA_HEALTH_OK,
                                               .camera1 = sst_cam::CAMERA_HEALTH_DOWN,
                                               .gpu = sst_cam::COMPONENT_STATUS_MISSING,
                                               .wifi = sst_cam::COMPONENT_STATUS_OK,
                                               .ethernet = sst_cam::COMPONENT_STATUS_OK,
                                               .bluetooth = sst_cam::COMPONENT_STATUS_OK,
                                               .storage = sst_cam::COMPONENT_STATUS_OK,
                                               .clock_synced = true};
        },
        {.ble = [] { return true; },
         .network = [] { return true; },
         .http = [] { return true; },
         .pipeline = [&] { return pipeline.Start(); }});
    startup.Poll();
    ASSERT_FALSE(pipeline.IsRunning());
    EXPECT_EQ(sst::control::LiveCameraHealth(pipeline, startup, false, 0),
              sst_cam::CAMERA_HEALTH_OK);
    EXPECT_EQ(sst::control::LiveCameraHealth(pipeline, startup, false, 1),
              sst_cam::CAMERA_HEALTH_DOWN);
    EXPECT_EQ(hardware->opened, 0);
}

TEST(VisionLivePipeline, HybridPreflightReportsCameraAcquisitionFailure) {
    auto hardware = std::make_shared<PairHardware>();
    hardware->FailAcquire();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    CollectSink record;
    CollectSink stream;
    VisionLivePipeline pipeline(capture, detector, tracker, director, renderer, record, stream);
    sst::control::StartupPreflight startup(
        [&] {
            return sst::control::StartupProbes{.camera0 = pipeline.CameraHealth(0).value(),
                                               .camera1 = pipeline.CameraHealth(1).value(),
                                               .gpu = sst_cam::COMPONENT_STATUS_OK,
                                               .wifi = sst_cam::COMPONENT_STATUS_OK,
                                               .ethernet = sst_cam::COMPONENT_STATUS_OK,
                                               .bluetooth = sst_cam::COMPONENT_STATUS_OK,
                                               .storage = sst_cam::COMPONENT_STATUS_OK,
                                               .clock_synced = true};
        },
        {.ble = [] { return true; },
         .network = [] { return true; },
         .http = [] { return true; },
         .pipeline = [&] { return pipeline.Start(); },
         .require_healthy_cameras = false});
    startup.Poll();
    EXPECT_TRUE(startup.Ready());
    EXPECT_EQ(hardware->opened, 2);
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (pipeline.IsRunning() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
    }
    startup.Poll();
    EXPECT_FALSE(pipeline.IsRunning());
    EXPECT_EQ(startup.CameraHealth(0), sst_cam::CAMERA_HEALTH_DOWN);
    EXPECT_EQ(startup.CameraHealth(1), sst_cam::CAMERA_HEALTH_DOWN);
    EXPECT_TRUE(record.first_pixels.empty());
    pipeline.Stop();
}

TEST(VisionLivePipeline, FailsSelectedCaptureWithoutFallback) {
    class FailingHardware final : public PairHardware {
       public:
        auto Open(int /*camera*/,
                  const sst::capture::argus::Settings& /*settings*/) -> void override {
            throw std::runtime_error("sensor unavailable");
        }
    };
    auto hardware = std::make_shared<FailingHardware>();
    sst::capture::argus::DirectCapture capture(hardware, true);
    PairDetector detector;
    sst::vision::RigEstimateGeometry geometry;
    sst::vision::DomainTracker tracker(geometry);
    sst::vision::DomainDirector director;
    sst::adapters::processing::OpenCvPostprocessor postprocessor(
        {.output_width = 4, .output_height = 2});
    sst::adapters::processing::CpuVirtualCameraRenderer renderer(postprocessor, 4, 2, CopyCpu);
    CollectSink record;
    CollectSink stream;
    VisionLivePipeline pipeline(capture, detector, tracker, director, renderer, record, stream);
    EXPECT_FALSE(pipeline.Start());
    EXPECT_FALSE(pipeline.IsRunning());
    EXPECT_EQ(pipeline.CameraHealth(0), sst_cam::CAMERA_HEALTH_DOWN);
    EXPECT_TRUE(record.first_pixels.empty());
    pipeline.Stop();
}
// NOLINTEND(readability-magic-numbers)
}  // namespace
}  // namespace sst::pipeline

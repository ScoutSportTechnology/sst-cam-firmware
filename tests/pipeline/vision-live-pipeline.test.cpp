#include "app/pipeline/services/vision-live/vision-live-pipeline.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <vector>

#include "adapters/processing/opencv/cpu-virtual-camera-renderer.hpp"
#include "adapters/processing/opencv/opencv-postprocessor.hpp"
#include "adapters/vision/domain-director.hpp"
#include "adapters/vision/domain-tracker.hpp"
#include "adapters/vision/rig-estimate-geometry.hpp"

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
    std::mutex mutex;
    std::array<std::deque<std::uint64_t>, 2> timestamps;
    int opened = 0;
    auto Modes(int /*camera*/) -> std::vector<std::uint64_t> override { return {33'333'334}; }
    auto Open(int /*camera*/, const sst::capture::argus::Settings& /*settings*/) -> void override {
        ++opened;
    }
    auto Acquire(int camera) -> std::optional<sst::capture::argus::Sample> override {
        std::lock_guard lock(mutex);
        auto& queue = timestamps[static_cast<std::size_t>(camera)];
        if (queue.empty()) {
            return std::nullopt;
        }
        const auto stamp = queue.front();
        queue.pop_front();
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
    auto Feed(std::uint64_t time) -> void {
        std::lock_guard lock(mutex);
        timestamps[0].push_back(time);
        timestamps[1].push_back(time + 1'000'000);
    }
};

class CollectSink final : public sst::buffer::IFrameSink {
   public:
    std::mutex mutex;
    std::condition_variable ready;
    std::vector<std::uint8_t> first_pixels;
    auto Push(const sst::capture::Frame& frame) -> void override {
        std::lock_guard lock(mutex);
        first_pixels.push_back(frame.planes[0].data[0]);
        ready.notify_all();
    }
    auto WaitFor(std::size_t count) -> bool {
        std::unique_lock lock(mutex);
        return ready.wait_for(lock, 5s, [&] { return first_pixels.size() >= count; });
    }
};

class PairDetector final : public sst::vision::IDetector {
   public:
    Results callback;
    auto Submit(std::uint64_t pair_id, const FramePair& pair) -> bool override {
        if (callback) {
            callback({pair_id,
                      static_cast<std::uint64_t>(pair.pts.count()),
                      "fixture",
                      0,
                      {{1,
                        sst::vision::DetectionClass::kPerson,
                        sst::vision::DetectionRole::kPlayer,
                        {2200, 900, 80, 160},
                        0.9F}}});
        }
        return true;
    }
    [[nodiscard]] auto Skipped() const -> std::uint64_t override { return 0; }
    auto SetResults(Results results) -> void override { callback = std::move(results); }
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

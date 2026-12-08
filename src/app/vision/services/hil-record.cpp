#include "app/vision/services/hil-record.hpp"

#include <cuda_runtime_api.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "adapters/processing/opencv/opencv-postprocessor.hpp"
#include "adapters/storage/filesystem/filesystem-disk-guard.hpp"
#include "adapters/storage/gstreamer/gst-continuous-recorder.hpp"
#include "adapters/storage/gstreamer/recorder-launch.hpp"
#include "adapters/storage/opencv/opencv-thumbnail-writer.hpp"
#include "app/storage/services/recording_service/recording-service.hpp"
#include "app/vision/services/detector-minute-counts.hpp"
#include "app/vision/services/detector-runner.hpp"
#include "domain/capture/models/frame.hpp"
#include "domain/processing/models/crop-rect.hpp"

namespace sst::vision {
namespace {
using Clock = std::chrono::steady_clock;
constexpr auto kRingDelay = std::chrono::milliseconds(1500);
constexpr auto kReportInterval = std::chrono::seconds(10);
constexpr double kNsPerMs = 1'000'000.0;
constexpr std::size_t kPercent = 100;
constexpr std::size_t kMedian = 50;
constexpr std::size_t kP99 = 99;
constexpr std::uint32_t kRecordWidth = 1920;
constexpr std::uint32_t kRecordHeight = 1080;

// Copy only the selected camera; the other GPU surface stays on the detector path.
// The recorder consumes a compact owned CPU frame via its usual postprocessor.
auto CopySelected(const sst::capture::VideoSurface& surface) -> sst::capture::Frame {
    surface.WaitForProducer();
    const auto width = surface.geometry.width;
    const auto height = surface.geometry.height;
    if (width == 0 || height == 0 || width % 2 != 0 || height % 2 != 0 || surface.luma == nullptr ||
        surface.chroma == nullptr || surface.luma_pitch < static_cast<int>(width) ||
        surface.chroma_pitch < static_cast<int>(width)) {
        throw std::invalid_argument("HIL recording requires pitched NV12 camera surface");
    }
    const auto luma_bytes = static_cast<std::size_t>(width) * height;
    auto pixels = std::make_shared<std::vector<std::uint8_t>>(luma_bytes * 3 / 2);
    auto check = [](cudaError_t result) {
        if (result != cudaSuccess) {
            throw std::runtime_error(std::string("HIL NV12 GPU copy: ") +
                                     cudaGetErrorString(result));
        }
    };
    check(cudaMemcpy2D(pixels->data(), width, surface.luma, surface.luma_pitch, width, height,
                       cudaMemcpyDeviceToHost));
    check(cudaMemcpy2D(pixels->data() + luma_bytes, width, surface.chroma, surface.chroma_pitch,
                       width, height / 2, cudaMemcpyDeviceToHost));
    sst::capture::Frame frame;
    frame.format = sst::common::PixelFormat::NV12;
    frame.memory = sst::common::MemoryType::CPU;
    frame.geometry = surface.geometry;
    frame.captured_at = Clock::now();
    frame.planes = {{width, pixels->data(), luma_bytes},
                    {width, pixels->data() + luma_bytes, luma_bytes / 2}};
    frame.owner = std::move(pixels);
    return frame;
}
}  // namespace

// NOLINTNEXTLINE(readability-function-cognitive-complexity)
auto RunHilRecording(std::shared_ptr<sst::capture::argus::Hardware> hardware, IDetector& detector,
                     Clock::duration duration, const std::filesystem::path& output_mp4,
                     std::ostream& output) -> int {
    if (!hardware || duration <= Clock::duration::zero() || !output_mp4.is_absolute() ||
        output_mp4.extension() != ".mp4" || std::filesystem::exists(output_mp4)) {
        throw std::invalid_argument(
            "HIL recording needs hardware, positive duration and a new absolute MP4 path");
    }
    std::filesystem::create_directories(output_mp4.parent_path());
    sst::adapters::storage::FilesystemDiskGuard disk_guard(output_mp4.parent_path(), std::nullopt);
    sst::storage::RecordingService recorder(
        std::make_unique<sst::adapters::storage::GstContinuousRecorder>(),
        std::make_unique<sst::adapters::storage::OpenCvThumbnailWriter>(), disk_guard);
    sst::adapters::processing::OpenCvPostprocessor postprocess;
    sst::capture::argus::DirectCapture capture(std::move(hardware), true);
    capture.Start();
    if (!recorder.StartRecording(
            output_mp4.string(),
            (output_mp4.parent_path() / (output_mp4.stem().string() + ".jpg")).string(),
            {static_cast<int>(kRecordWidth), static_cast<int>(kRecordHeight),
             sst::adapters::storage::kRecorderDefaultFramerate})) {
        throw std::runtime_error("HIL recording failed to start normal MP4 recorder");
    }
    std::mutex results_mutex;
    std::vector<double> latencies_ms;
    DetectorMinuteCounts minute_counts;
    std::uint64_t detections = 0;
    const auto start = Clock::now();
    detector.SetResults([&](const DetectionSet& set) {
        std::lock_guard lock(results_mutex);
        latencies_ms.push_back(static_cast<double>(set.inference_latency_ns) / kNsPerMs);
        detections += set.detections.size();
        minute_counts.Record(Clock::now() - start, set.detections.size());
    });
    auto next_report = start + kReportInterval;
    std::uint64_t paired = 0;
    std::uint64_t recorded = 0;
    std::uint64_t skipped = 0;
    sst::pipeline::FramePairRingStats ring_stats;
    sst::pipeline::PairStats pairing_stats;
    const auto consume = [&](DetectorRunner& runner, Clock::time_point now) {
        const auto now_ns =
            std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch());
        while (auto pair = capture.PopDue(now_ns, kRingDelay)) {
            runner.Offer(paired++, *pair);
            // Record at the normal 30fps cadence, from the same live pair the detector sees.
            auto source = CopySelected(pair->cam0);
            if (auto frame = postprocess.Process(
                    source, {0, 0, source.geometry.width, source.geometry.height})) {
                recorder.Push(*frame);
                ++recorded;
            }
        }
    };
    try {
        {
            DetectorRunner runner(detector, true);
            while (Clock::now() - start < duration) {
                consume(runner, Clock::now());
                capture.Poll(0);
                capture.Poll(1);
                consume(runner, Clock::now());
                const auto now = Clock::now();
                if (now >= next_report) {
                    output << "detector_progress elapsed_s="
                           << std::chrono::duration<double>(now - start).count()
                           << " paired=" << paired << " recorded=" << recorded
                           << " skipped=" << runner.Skipped() << '\n';
                    output.flush();
                    next_report = now + kReportInterval;
                }
            }
            // Drain buffered pairs without extending the measurement window.
            consume(runner, Clock::now() + kRingDelay);
            skipped = runner.Skipped();
        }
        detector.SetResults({});
        ring_stats = capture.Stats();
        pairing_stats = capture.PairingStats();
        capture.Stop();
        const auto stopped = recorder.Stop();
        std::sort(latencies_ms.begin(), latencies_ms.end());
        const auto percentile = [&](std::size_t percent) {
            return latencies_ms.empty()
                       ? 0.0
                       : latencies_ms[(latencies_ms.size() - 1) * percent / kPercent];
        };
        const auto elapsed = std::chrono::duration<double>(Clock::now() - start).count();
        minute_counts.Write(Clock::now() - start, output);
        output << "detector_final elapsed_s=" << elapsed << " paired=" << paired
               << " results=" << latencies_ms.size() << " detections=" << detections
               << " hz=" << static_cast<double>(latencies_ms.size()) / elapsed
               << " latency_p50_ms=" << percentile(kMedian)
               << " latency_p99_ms=" << percentile(kP99) << " skipped=" << skipped
               << " capture_ring_dropped=" << ring_stats.dropped
               << " capture_pair_dropped=" << pairing_stats.dropped[0] + pairing_stats.dropped[1]
               << " recorded=" << recorded << " recording_ok=" << stopped.success
               << " recording_file=" << stopped.file_path.string() << '\n';
        output.flush();
        return stopped.success && recorded > 0 && !latencies_ms.empty() ? 0 : 1;
    } catch (...) {
        detector.SetResults({});
        capture.Stop();
        (void)recorder.Stop();
        throw;
    }
}

}  // namespace sst::vision

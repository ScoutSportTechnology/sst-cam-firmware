#include "app/vision/services/detector-diagnostic.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <stdexcept>
#include <vector>

#include "app/vision/services/detector-minute-counts.hpp"
#include "app/vision/services/detector-runner.hpp"

namespace sst::vision {
namespace {
using Clock = std::chrono::steady_clock;
constexpr auto kRingDelay = std::chrono::milliseconds(1500);
constexpr auto kReportInterval = std::chrono::seconds(10);
constexpr double kNanosecondsPerMillisecond = 1'000'000.0;
constexpr std::size_t kPercent = 100;
constexpr std::size_t kMedianPercent = 50;
constexpr std::size_t kP99Percent = 99;
}  // namespace

auto RunDetectorDiagnostic(std::shared_ptr<sst::capture::argus::Hardware> hardware,
                           IDetector& detector, Clock::duration duration,
                           std::ostream& output) -> int {
    if (!hardware || duration <= Clock::duration::zero()) {
        throw std::invalid_argument("detector diagnostic requires hardware and positive duration");
    }
    sst::capture::argus::DirectCapture capture(std::move(hardware), true);
    std::mutex results_mutex;
    std::vector<double> latencies_ms;
    DetectorMinuteCounts minute_counts;
    std::uint64_t detections = 0;
    capture.Start();
    const auto start = Clock::now();
    detector.SetResults([&](const DetectionSet& set) {
        std::lock_guard lock(results_mutex);
        latencies_ms.push_back(static_cast<double>(set.inference_latency_ns) /
                               kNanosecondsPerMillisecond);
        detections += set.detections.size();
        minute_counts.Record(Clock::now() - start, set.detections.size());
    });
    auto next_report = start + kReportInterval;
    std::uint64_t pair_id = 0;
    std::uint64_t last_skips = 0;
    {
        DetectorRunner runner(detector, true);
        while (Clock::now() - start < duration) {
            const auto drain = [&] {
                const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                    Clock::now().time_since_epoch());
                while (auto pair = capture.PopDue(now, kRingDelay)) {
                    runner.Offer(pair_id++, *pair);
                }
            };
            drain();
            capture.Poll(0);
            capture.Poll(1);
            drain();
            const auto now = Clock::now();
            if (now >= next_report) {
                last_skips = runner.Skipped();
                output << "detector_progress elapsed_s="
                       << std::chrono::duration<double>(now - start).count()
                       << " paired=" << pair_id << " skipped=" << last_skips << '\n';
                output.flush();
                next_report = now + kReportInterval;
            }
        }
        const auto flush_time =
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()) +
            kRingDelay;
        while (auto pair = capture.PopDue(flush_time, kRingDelay)) {
            runner.Offer(pair_id++, *pair);
        }
        last_skips = runner.Skipped();
    }
    detector.SetResults({});
    capture.Stop();
    std::sort(latencies_ms.begin(), latencies_ms.end());
    const auto percentile = [&](std::size_t percentage) {
        return latencies_ms.empty()
                   ? 0.0
                   : latencies_ms[(latencies_ms.size() - 1) * percentage / kPercent];
    };
    const auto duration_elapsed = Clock::now() - start;
    const auto elapsed = std::chrono::duration<double>(duration_elapsed).count();
    minute_counts.Write(duration_elapsed, output);
    output << "detector_final elapsed_s=" << elapsed << " paired=" << pair_id
           << " results=" << latencies_ms.size() << " detections=" << detections
           << " hz=" << static_cast<double>(latencies_ms.size()) / elapsed
           << " latency_p50_ms=" << percentile(kMedianPercent)
           << " latency_p99_ms=" << percentile(kP99Percent) << " skipped=" << last_skips
           << " capture_ring_dropped=" << capture.Stats().dropped << " capture_pair_dropped="
           << capture.PairingStats().dropped[0] + capture.PairingStats().dropped[1] << '\n';
    output.flush();
    return latencies_ms.empty() ? 1 : 0;
}

}  // namespace sst::vision

#include "app/capture/services/capture-diagnostic.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace sst::capture {
namespace {
using Clock = std::chrono::steady_clock;
constexpr auto kReportInterval = std::chrono::seconds(10);
constexpr auto kRingDelay = std::chrono::milliseconds(1500);
constexpr auto kWarmup = std::chrono::seconds(5);
constexpr std::uint64_t kExposureToleranceNs = 2;
constexpr std::size_t kRequestHistoryLength = 8;
constexpr float kGainTolerance = 0.02F;
constexpr float kConvergenceTolerance = 0.05F;
constexpr std::size_t kMeterWindowFrames = 30;
constexpr double kNanosecondsPerSecond = 1'000'000'000.0;
constexpr std::uint64_t kFramePeriodNs = 33'333'333;
constexpr std::uint64_t kGapThresholdNs = 50'000'000;
constexpr std::size_t kMaxSkewSamples = 100'000;
constexpr double kNanosecondsPerMillisecond = 1'000'000.0;

class MeasuredHardware final : public argus::Hardware {
   public:
    MeasuredHardware(std::shared_ptr<argus::Hardware> delegate, std::ostream& output,
                     float target_luma)
        : delegate_(std::move(delegate)),
          output_(output),
          target_luma_(target_luma),
          meter_(target_luma) {}
    auto Modes(int camera) -> std::vector<std::uint64_t> override {
        return delegate_->Modes(camera);
    }
    auto Open(int camera, const argus::Settings& settings) -> void override {
        delegate_->Open(camera, settings);
        const auto request_id = delegate_->RequestId(camera);
        if (request_id != 0) {
            request_history_[camera][request_id] = delegate_->InitialControls(camera);
        }
    }
    auto Limits(int camera) -> argus::GainLimits override { return delegate_->Limits(camera); }
    auto RequestId(int camera) -> std::uint32_t override { return delegate_->RequestId(camera); }
    auto InitialControls(int camera) -> argus::Controls override {
        return delegate_->InitialControls(camera);
    }
    auto Acquire(int camera) -> std::optional<argus::Sample> override {
        auto sample = delegate_->Acquire(camera);
        if (sample) {
            Record(camera, *sample);
        }
        return sample;
    }
    auto Record(int camera, const argus::Sample& value) -> void {
        const auto* sample = &value;
        auto& previous = last_timestamp_[camera];
        if (previous != 0) {
            if (sample->timestamp_ns <= previous) {
                ++gaps_[camera];
            } else if (sample->timestamp_ns > previous + kGapThresholdNs) {
                ++gaps_[camera];
                dropped_[camera] +=
                    (sample->timestamp_ns - previous + kFramePeriodNs / 2) / kFramePeriodNs - 1;
            }
        }
        previous = sample->timestamp_ns;
        const bool id_gap = sample->capture_id != 0 && last_capture_id_[camera] != 0 &&
                            sample->capture_id != last_capture_id_[camera] + 1;
        id_gaps_[camera] += id_gap ? 1 : 0;
        last_capture_id_[camera] = sample->capture_id;
        ++frames_[camera];
        applied_[camera] = *sample;
        if (first_timestamp_ == 0) {
            first_timestamp_ = sample->timestamp_ns;
        }
        const bool steady =
            sample->timestamp_ns >=
            first_timestamp_ +
                std::chrono::duration_cast<std::chrono::nanoseconds>(kWarmup).count();
        CountWindow(camera, *sample, steady, id_gap);
        const auto matched = request_history_[camera].find(sample->request_id);
        const bool known_request = matched != request_history_[camera].end();
        const auto& request = known_request ? matched->second : requested_[camera];
        const bool mismatch =
            known_request &&
            ((sample->exposure_ns > request.exposure_ns
                  ? sample->exposure_ns - request.exposure_ns
                  : request.exposure_ns - sample->exposure_ns) > kExposureToleranceNs ||
             std::abs(sample->analog_gain - request.analog_gain) > kGainTolerance ||
             std::abs(sample->isp_gain - request.isp_gain) > kGainTolerance ||
             std::abs(sample->wb_red - request.wb_red) > kGainTolerance ||
             std::abs(sample->wb_blue - request.wb_blue) > kGainTolerance);
        steady_mismatch_[camera] += steady && (mismatch || !known_request) ? 1 : 0;
        output_ << "capture_frame camera=" << camera << " id=" << sample->capture_id
                << " sensor_ts=" << sample->timestamp_ns << " luma=" << sample->luma
                << " steady=" << steady << " requested_seq=" << requested_count_[camera]
                << " requested_client_data=" << sample->request_id
                << " known_request=" << known_request
                << " requested_exposure_ns=" << request.exposure_ns
                << " applied_exposure_ns=" << sample->exposure_ns
                << " requested_analog=" << request.analog_gain
                << " applied_analog=" << sample->analog_gain
                << " requested_isp=" << request.isp_gain << " applied_isp=" << sample->isp_gain
                << " requested_wb=" << request.wb_red << ',' << request.wb_blue
                << " applied_wb=" << sample->wb_red << ',' << sample->wb_blue
                << " mismatch=" << mismatch << '\n';
    }
    auto CountWindow(int camera, const argus::Sample& sample, bool steady, bool id_gap) -> void {
        if (!steady) {
            ++warmup_frames_[camera];
            startup_dropped_[camera] = dropped_[camera];
            return;
        }
        if (first_steady_timestamp_ == 0) {
            first_steady_timestamp_ = sample.timestamp_ns;
        }
        ++steady_frames_[camera];
        steady_id_gaps_[camera] += id_gap ? 1 : 0;
        const auto previous = last_steady_timestamp_[camera];
        if (previous != 0 && sample.timestamp_ns <= previous) {
            ++steady_gaps_[camera];
        } else if (previous != 0 && sample.timestamp_ns > previous + kGapThresholdNs) {
            ++steady_gaps_[camera];
            steady_dropped_[camera] +=
                (sample.timestamp_ns - previous + kFramePeriodNs / 2) / kFramePeriodNs - 1;
        }
        last_steady_timestamp_[camera] = sample.timestamp_ns;
    }
    auto CountMeter(const std::array<argus::Sample, 2>& samples) -> void {
        const float combined = (samples[0].luma + samples[1].luma) / 2;
        meter_.Observe({.timestamp_ns = std::max(samples[0].timestamp_ns, samples[1].timestamp_ns),
                        .luma = combined});
        output_ << "capture_meter sensor_ts="
                << std::max(samples[0].timestamp_ns, samples[1].timestamp_ns)
                << " luma=" << combined << " request_ids=" << samples[0].request_id << ','
                << samples[1].request_id << '\n';
    }
    auto Release(std::pair<int, int> slot) -> void override { delegate_->Release(slot); }
    auto Apply(int camera, const argus::Controls& controls) -> void override {
        delegate_->Apply(camera, controls);
        requested_[camera] = controls;
        const auto request_id = delegate_->RequestId(camera);
        if (request_id != 0) {
            request_history_[camera][request_id] = controls;
            if (request_history_[camera].size() > kRequestHistoryLength) {
                request_history_[camera].erase(request_history_[camera].begin());
            }
        }
        ++requested_count_[camera];
    }
    auto Close(int camera) -> void override { delegate_->Close(camera); }

    std::array<std::uint64_t, 2> frames_{};
    std::array<std::uint64_t, 2> gaps_{};
    std::array<std::uint64_t, 2> dropped_{};
    std::array<std::uint64_t, 2> last_timestamp_{};
    std::array<argus::Sample, 2> applied_{};
    std::array<argus::Controls, 2> requested_{};
    std::array<std::uint64_t, 2> requested_count_{};
    std::array<std::map<std::uint32_t, argus::Controls>, 2> request_history_{};
    std::array<std::uint64_t, 2> steady_frames_{};
    std::array<std::uint64_t, 2> warmup_frames_{};
    std::uint64_t steady_pairs_{0};
    auto CountPair(const sst::pipeline::FramePair& pair) -> void {
        const auto threshold =
            static_cast<std::int64_t>(first_timestamp_) +
            std::chrono::duration_cast<std::chrono::nanoseconds>(kWarmup).count();
        steady_pairs_ +=
            pair.cam0.capture_pts.count() >= threshold && pair.cam1.capture_pts.count() >= threshold
                ? 1
                : 0;
    }
    std::array<std::uint64_t, 2> steady_gaps_{};
    std::array<std::uint64_t, 2> steady_dropped_{};
    std::array<std::uint64_t, 2> startup_dropped_{};
    std::array<std::uint64_t, 2> last_steady_timestamp_{};
    std::array<std::uint64_t, 2> steady_mismatch_{};
    std::array<std::uint64_t, 2> last_capture_id_{};
    std::array<std::uint64_t, 2> id_gaps_{};
    std::array<std::uint64_t, 2> steady_id_gaps_{};
    std::uint64_t first_timestamp_{0};
    std::uint64_t first_steady_timestamp_{0};
    MeterEvaluator meter_;
    [[nodiscard]] auto Meter() const -> MeterStats { return meter_.Stats(); }
    [[nodiscard]] auto TargetLuma() const -> float { return target_luma_; }

   private:
    std::shared_ptr<argus::Hardware> delegate_;
    std::ostream& output_;
    float target_luma_;
};

auto MemAvailableKib() -> std::uint64_t {
    std::ifstream meminfo("/proc/meminfo");
    std::string key;
    std::uint64_t value = 0;
    while (meminfo >> key >> value) {
        if (key == "MemAvailable:") {
            return value;
        }
        std::string unit;
        std::getline(meminfo, unit);
    }
    return 0;
}

auto Report(std::ostream& output, const MeasuredHardware& hardware,
            const argus::DirectCapture& capture, std::vector<double>& skews, std::uint64_t paired,
            std::chrono::duration<double> elapsed, std::uint64_t min_mem_kib,
            bool final = false) -> void {
    const auto elapsed_seconds = elapsed.count();
    const auto steady_seconds =
        hardware.first_steady_timestamp_ == 0
            ? 0.0
            : std::max(0.0, elapsed_seconds - static_cast<double>(hardware.first_steady_timestamp_ -
                                                                  hardware.first_timestamp_) /
                                                  kNanosecondsPerSecond);
    std::sort(skews.begin(), skews.end());
    const double p99 = skews.empty() ? 0 : skews[(skews.size() - 1) * 99 / 100];
    const auto ring = capture.Stats();
    // Pair coverage uses the busier sensor's expected frame count as denominator.
    const auto expected = std::max(hardware.frames_[0] + hardware.dropped_[0],
                                   hardware.frames_[1] + hardware.dropped_[1]);
    const auto captured = paired + ring.depth;
    const auto steady_pairs = hardware.steady_pairs_;
    const auto terminal = final ? capture.PairingStats().pending : std::array<std::size_t, 2>{};
    const auto eligible =
        std::max(hardware.steady_frames_[0] + hardware.steady_dropped_[0] -
                     std::min<std::uint64_t>(hardware.steady_frames_[0], terminal[0]),
                 hardware.steady_frames_[1] + hardware.steady_dropped_[1] -
                     std::min<std::uint64_t>(hardware.steady_frames_[1], terminal[1]));
    const auto steady_coverage =
        eligible == 0 ? 0.0
                      : 100.0 * static_cast<double>(steady_pairs) / static_cast<double>(eligible);
    const auto coverage =
        expected == 0 ? 0.0 : 100.0 * static_cast<double>(captured) / static_cast<double>(expected);
    // `dropped` is inferred from sensor timestamp gaps; it is not an Argus drop counter.
    const auto meter = hardware.Meter();
    output << "capture_diag ae_target_luma=" << hardware.TargetLuma()
           << " elapsed_s=" << elapsed_seconds
           << " fps0=" << static_cast<double>(hardware.frames_[0]) / elapsed_seconds
           << " fps1=" << static_cast<double>(hardware.frames_[1]) / elapsed_seconds
           << " steady_fps0="
           << static_cast<double>(hardware.steady_frames_[0]) / std::max(steady_seconds, 1.0)
           << " steady_fps1="
           << static_cast<double>(hardware.steady_frames_[1]) / std::max(steady_seconds, 1.0)
           << " steady_frames0=" << hardware.steady_frames_[0]
           << " steady_frames1=" << hardware.steady_frames_[1]
           << " steady_elapsed_s=" << steady_seconds
           << " startup_dropped0=" << hardware.startup_dropped_[0]
           << " startup_dropped1=" << hardware.startup_dropped_[1]
           << " steady_dropped0=" << hardware.steady_dropped_[0]
           << " steady_dropped1=" << hardware.steady_dropped_[1]
           << " steady_gaps0=" << hardware.steady_gaps_[0]
           << " steady_gaps1=" << hardware.steady_gaps_[1]
           << " capture_id_gaps0=" << hardware.id_gaps_[0]
           << " capture_id_gaps1=" << hardware.id_gaps_[1]
           << " steady_id_gaps0=" << hardware.steady_id_gaps_[0]
           << " steady_id_gaps1=" << hardware.steady_id_gaps_[1]
           << " steady_mismatch0=" << hardware.steady_mismatch_[0]
           << " steady_mismatch1=" << hardware.steady_mismatch_[1]
           << " ae_converged_frames=" << meter.first_in_band_frame
           << " ae_converged_seconds=" << meter.first_in_band_seconds
           << " ae_median_stayed=" << (meter.first_in_band_frame != 0 && meter.stayed_in_band)
           << " ae_median_failures=" << meter.median_failures << " ae_frames_in_band_pct="
           << (meter.total_frames == 0 ? 0.0
                                       : 100.0 * static_cast<double>(meter.in_band_frames) /
                                             static_cast<double>(meter.total_frames))
           << " ae_longest_excursion_frames=" << meter.longest_excursion_frames
           << " ae_longest_excursion_ms=" << meter.longest_excursion_ms
           << " ae_min_sample=" << meter.min_sample << " ae_max_sample=" << meter.max_sample
           << " dropped0=" << hardware.dropped_[0] << " dropped1=" << hardware.dropped_[1]
           << " gaps0=" << hardware.gaps_[0] << " gaps1=" << hardware.gaps_[1]
           << " paired=" << captured << " pair_coverage_pct=" << coverage
           << " steady_pair_coverage_pct=" << steady_coverage
           << " terminal_unpaired0=" << terminal[0] << " terminal_unpaired1=" << terminal[1]
           << " ring_dropped=" << ring.dropped << " ring_depth=" << ring.depth
           << " ring_target_ms=1500" << " skew_p99_ms=" << p99
           << " mem_available_kib=" << MemAvailableKib() << " mem_available_min_kib=" << min_mem_kib
           << " requested_exposure_ns=" << hardware.requested_[0].exposure_ns << ','
           << hardware.requested_[1].exposure_ns
           << " applied_exposure_ns=" << hardware.applied_[0].exposure_ns << ','
           << hardware.applied_[1].exposure_ns
           << " requested_analog=" << hardware.requested_[0].analog_gain << ','
           << hardware.requested_[1].analog_gain
           << " applied_analog=" << hardware.applied_[0].analog_gain << ','
           << hardware.applied_[1].analog_gain
           << " requested_isp=" << hardware.requested_[0].isp_gain << ','
           << hardware.requested_[1].isp_gain << " applied_isp=" << hardware.applied_[0].isp_gain
           << ',' << hardware.applied_[1].isp_gain
           << " requested_wb_red=" << hardware.requested_[0].wb_red << ','
           << hardware.requested_[1].wb_red << " applied_wb_red=" << hardware.applied_[0].wb_red
           << ',' << hardware.applied_[1].wb_red
           << " requested_wb_blue=" << hardware.requested_[0].wb_blue << ','
           << hardware.requested_[1].wb_blue << " applied_wb_blue=" << hardware.applied_[0].wb_blue
           << ',' << hardware.applied_[1].wb_blue << '\n';
    output.flush();
}
}  // namespace

auto MeterEvaluator::Observe(const argus::Sample& combined_meter) -> void {
    const float combined_luma = combined_meter.luma;
    const auto sensor_timestamp_ns = combined_meter.timestamp_ns;
    if (stats_.total_frames == 0) {
        first_timestamp_ns_ = sensor_timestamp_ns;
    }
    ++stats_.total_frames;
    stats_.min_sample = std::min(stats_.min_sample, combined_luma);
    stats_.max_sample = std::max(stats_.max_sample, combined_luma);
    const bool in_band = std::abs(combined_luma - target_luma_) <= kConvergenceTolerance;
    stats_.in_band_frames += in_band ? 1 : 0;
    recent_.push_back(combined_luma);
    if (recent_.size() > kMeterWindowFrames) {
        recent_.pop_front();
    }
    if (in_band && stats_.first_in_band_frame == 0) {
        recent_.clear();
        recent_.push_back(combined_luma);
        stats_.first_in_band_frame = stats_.total_frames;
        stats_.first_in_band_seconds =
            static_cast<double>(sensor_timestamp_ns - first_timestamp_ns_) / kNanosecondsPerSecond;
    }
    if (stats_.first_in_band_frame == 0) {
        return;
    }
    if (!in_band) {
        if (excursion_frames_ == 0) {
            excursion_start_ns_ = sensor_timestamp_ns;
        }
        ++excursion_frames_;
        if (excursion_frames_ > stats_.longest_excursion_frames) {
            stats_.longest_excursion_frames = excursion_frames_;
            stats_.longest_excursion_ms =
                static_cast<double>(sensor_timestamp_ns - excursion_start_ns_ + kFramePeriodNs) /
                kNanosecondsPerMillisecond;
        }
    } else {
        excursion_frames_ = 0;
    }
    if (recent_.size() == kMeterWindowFrames) {
        std::array<float, kMeterWindowFrames> sorted{};
        std::copy(recent_.begin(), recent_.end(), sorted.begin());
        std::sort(sorted.begin(), sorted.end());
        const float median = (sorted[14] + sorted[15]) / 2;
        if (std::abs(median - target_luma_) > kConvergenceTolerance) {
            stats_.stayed_in_band = false;
            ++stats_.median_failures;
        }
    }
}

auto RunCaptureDiagnostic(std::shared_ptr<argus::Hardware> hardware,
                          std::chrono::steady_clock::duration duration, std::ostream& output,
                          float target_luma) -> int {
    if (!hardware || duration <= Clock::duration::zero()) {
        throw std::invalid_argument("capture diagnostic requires hardware and positive duration");
    }
    auto measured = std::make_shared<MeasuredHardware>(std::move(hardware), output, target_luma);
    argus::DirectCapture capture(measured, true);
    capture.SetTargetLuma(target_luma);
    capture.SetMeterObserver(
        [measured](const std::array<argus::Sample, 2>& samples) { measured->CountMeter(samples); });
    capture.Start();
    const auto start = Clock::now();
    auto next_report = start + kReportInterval;
    std::uint64_t paired = 0;
    std::uint64_t min_mem_kib = MemAvailableKib();
    std::vector<double> skews;
    auto next_memory_sample = start;
    // Serial hardware acquires may wait up to 200ms each; HIL determines sustainable fps.
    while (Clock::now() - start < duration) {
        // Drain before capture too: a 45-pair ring at 30 fps is exactly 1.5s deep.
        const auto before =
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch());
        while (auto pair = capture.PopDue(before, kRingDelay)) {
            ++paired;
            measured->CountPair(*pair);
            if (skews.size() < kMaxSkewSamples) {
                skews.push_back(static_cast<double>(pair->skew.count()) /
                                kNanosecondsPerMillisecond);
            }
        }
        capture.Poll(0);
        capture.Poll(1);
        const auto now = Clock::now();
        const auto now_ns =
            std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch());
        while (auto pair = capture.PopDue(now_ns, kRingDelay)) {
            ++paired;
            measured->CountPair(*pair);
            if (skews.size() < kMaxSkewSamples) {
                skews.push_back(static_cast<double>(pair->skew.count()) /
                                kNanosecondsPerMillisecond);
            }
        }
        if (now >= next_memory_sample) {
            min_mem_kib = std::min(min_mem_kib, MemAvailableKib());
            next_memory_sample = now + std::chrono::seconds(1);
        }
        if (now >= next_report) {
            Report(output, *measured, capture, skews, paired,
                   std::chrono::duration<double>(now - start), min_mem_kib);
            next_report = now + kReportInterval;
        }
    }
    const auto elapsed = std::chrono::duration<double>(Clock::now() - start);
    const auto final_ns =
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()) +
        kRingDelay;
    while (auto pair = capture.PopDue(final_ns, kRingDelay)) {
        ++paired;
        measured->CountPair(*pair);
        if (skews.size() < kMaxSkewSamples) {
            skews.push_back(static_cast<double>(pair->skew.count()) / kNanosecondsPerMillisecond);
        }
    }
    min_mem_kib = std::min(min_mem_kib, MemAvailableKib());
    Report(output, *measured, capture, skews, paired, elapsed, min_mem_kib, true);
    const bool has_pairs = paired > 0;
    capture.Stop();
    return has_pairs ? 0 : 1;
}
}  // namespace sst::capture

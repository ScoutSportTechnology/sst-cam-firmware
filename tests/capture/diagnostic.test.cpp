#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <memory>
#include <regex>
#include <sstream>
#include <vector>

#include "app/capture/services/capture-diagnostic.hpp"

namespace sst::capture::test {
namespace {
constexpr std::uint64_t kFramePeriodNs = 33'333'333;
constexpr float kTestLuma = 0.4F;
constexpr float kMedianTarget = 0.30F;
constexpr float kIsolatedDip = 0.249F;
constexpr float kPreEntryLuma = 0.10F;
constexpr float kSustainedDip = 0.20F;
constexpr int kShortRunFrames = 90;
constexpr int kLongRunFrames = 120;
constexpr int kPreEntryFrames = 20;
constexpr int kPreEntryRunFrames = 60;
constexpr int kFirstDipFrame = 40;
constexpr int kSecondDipFrame = 70;
constexpr int kDipEndFrame = 85;
class DiagnosticHardware final : public argus::Hardware {
   public:
    auto Modes(int /*camera*/) -> std::vector<std::uint64_t> override { return {kFramePeriodNs}; }
    auto Open(int /*camera*/, const argus::Settings& /*settings*/) -> void override { ++opened; }
    auto Acquire(int camera) -> std::optional<argus::Sample> override {
        if (acquired[camera] >= max_frames[camera]) {
            return std::nullopt;
        }
        const auto frame = ++acquired[camera];
        return argus::Sample{
            .slot = frame % argus::kPoolBuffers,
            .request_id = request_id[camera],
            .timestamp_ns = epoch_ns + static_cast<std::uint64_t>(frame) * kFramePeriodNs,
            .luma = luma[camera],
            .red = 1.F,
            .blue = 1.F,
            .exposure_ns = argus::kFlickerExposureNs,
            .analog_gain = 1.F,
            .isp_gain = 1.F,
            .wb_red = 1.F,
            .wb_blue = 1.F};
    }
    auto Release(std::pair<int, int> /*slot*/) -> void override { ++released; }
    auto Apply(int camera, const argus::Controls& controls) -> void override {
        ++applied;
        last_request[camera] = controls;
        ++request_id[camera];
    }
    auto RequestId(int camera) -> std::uint32_t override { return request_id[camera]; }
    auto Close(int /*camera*/) -> void override { ++closed; }
    int opened = 0;
    int closed = 0;
    int released = 0;
    int applied = 0;
    std::array<int, 2> acquired{};
    std::array<float, 2> luma{kTestLuma, kTestLuma};
    std::array<int, 2> max_frames{100'000, 100'000};
    std::array<std::uint32_t, 2> request_id{};
    std::array<argus::Controls, 2> last_request{};
    std::uint64_t epoch_ns =
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                       std::chrono::steady_clock::now().time_since_epoch())
                                       .count());
};
}  // namespace

TEST(CaptureDiagnosticTest, CapturesPairsReportsMetricsAndClosesBothCameras) {
    auto hardware = std::make_shared<DiagnosticHardware>();
    constexpr std::uint64_t kTimestampLeadNs = 10'000'000'000ULL;
    hardware->epoch_ns -= kTimestampLeadNs;
    std::ostringstream output;
    EXPECT_EQ(RunCaptureDiagnostic(hardware, std::chrono::milliseconds(30), output), 0);
    EXPECT_EQ(hardware->opened, 2);
    EXPECT_EQ(hardware->closed, 2);
    EXPECT_EQ(hardware->released, hardware->acquired[0] + hardware->acquired[1]);
    EXPECT_GT(hardware->applied, 0);
    const auto metrics = output.str();
    EXPECT_TRUE(std::regex_search(metrics, std::regex(R"(paired=[1-9][0-9]*)")));
    EXPECT_TRUE(std::regex_search(metrics, std::regex(R"(pair_coverage_pct=[1-9][0-9]*)")));
    EXPECT_NE(metrics.find("mem_available_min_kib="), std::string::npos);
    EXPECT_NE(metrics.find("ring_target_ms=1500"), std::string::npos);
    EXPECT_NE(metrics.find("skew_p99_ms="), std::string::npos);
    EXPECT_NE(metrics.find("mem_available_kib="), std::string::npos);
    EXPECT_NE(metrics.find("requested_exposure_ns="), std::string::npos);
    EXPECT_NE(metrics.find("applied_exposure_ns="), std::string::npos);
    EXPECT_NE(metrics.find("capture_frame camera=0"), std::string::npos);
    EXPECT_NE(metrics.find("capture_frame camera=1"), std::string::npos);
    EXPECT_NE(metrics.find(" luma="), std::string::npos);
    EXPECT_NE(metrics.find("steady_fps0="), std::string::npos);
    EXPECT_NE(metrics.find("startup_dropped0="), std::string::npos);
    EXPECT_NE(metrics.find("steady_mismatch0="), std::string::npos);
    EXPECT_NE(metrics.find("ae_converged_frames="), std::string::npos);
    EXPECT_NE(metrics.find("steady_pair_coverage_pct="), std::string::npos);
    EXPECT_NE(metrics.find("steady_id_gaps0="), std::string::npos);
    EXPECT_NE(metrics.find("requested_client_data="), std::string::npos);
}

TEST(CaptureDiagnosticTest, DiagnosticUsesItsTargetToScoreConvergence) {
    auto hardware = std::make_shared<DiagnosticHardware>();
    constexpr std::uint64_t kTimestampLeadNs = 10'000'000'000ULL;
    hardware->epoch_ns -= kTimestampLeadNs;
    std::ostringstream output;
    constexpr float kDiagnosticTarget = 0.30F;
    ASSERT_EQ(
        RunCaptureDiagnostic(hardware, std::chrono::milliseconds(30), output, kDiagnosticTarget),
        0);
    EXPECT_NE(output.str().find("ae_target_luma=0.3"), std::string::npos);
    EXPECT_NE(output.str().find("ae_converged_frames=0"), std::string::npos);
}

TEST(CaptureDiagnosticTest, ScoresCombinedMeterInsteadOfEachCamera) {
    auto hardware = std::make_shared<DiagnosticHardware>();
    constexpr float kTarget = 0.30F;
    constexpr float kLowView = 0.20F;
    constexpr float kHighView = 0.40F;
    constexpr std::uint64_t kTimestampLeadNs = 10'000'000'000ULL;
    hardware->luma = {kLowView, kHighView};
    hardware->epoch_ns -= kTimestampLeadNs;
    std::ostringstream output;
    ASSERT_EQ(RunCaptureDiagnostic(hardware, std::chrono::milliseconds(30), output, kTarget), 0);
    EXPECT_NE(output.str().find("ae_converged_frames=1"), std::string::npos);
}

TEST(CaptureDiagnosticTest, IgnoresIsolatedDipsInThirtyFrameMedian) {
    MeterEvaluator meter(kMedianTarget);
    for (int frame = 0; frame < kShortRunFrames; ++frame) {
        meter.Observe({.timestamp_ns = static_cast<std::uint64_t>(frame + 1) * kFramePeriodNs,
                       .luma = frame == kFirstDipFrame || frame == kSecondDipFrame
                                   ? kIsolatedDip
                                   : kMedianTarget});
    }
    const auto stats = meter.Stats();
    EXPECT_TRUE(stats.stayed_in_band);
    EXPECT_EQ(stats.first_in_band_frame, 1);
    EXPECT_EQ(stats.median_failures, 0);
    EXPECT_EQ(stats.in_band_frames, 88);
    EXPECT_EQ(stats.longest_excursion_frames, 1);
    EXPECT_NEAR(stats.longest_excursion_ms, 33.333, 0.01);
    EXPECT_FLOAT_EQ(stats.min_sample, kIsolatedDip);
    EXPECT_FLOAT_EQ(stats.max_sample, kMedianTarget);
}

TEST(CaptureDiagnosticTest, ExcludesPreEntryFramesFromStayWindow) {
    MeterEvaluator meter(kMedianTarget);
    for (int frame = 0; frame < kPreEntryRunFrames; ++frame) {
        meter.Observe({.timestamp_ns = static_cast<std::uint64_t>(frame + 1) * kFramePeriodNs,
                       .luma = frame < kPreEntryFrames ? kPreEntryLuma : kMedianTarget});
    }
    const auto stats = meter.Stats();
    EXPECT_EQ(stats.first_in_band_frame, 21);
    EXPECT_TRUE(stats.stayed_in_band);
    EXPECT_EQ(stats.median_failures, 0);
}

TEST(CaptureDiagnosticTest, RejectsSustainedFortyFiveFrameDip) {
    MeterEvaluator meter(kMedianTarget);
    for (int frame = 0; frame < kLongRunFrames; ++frame) {
        meter.Observe({.timestamp_ns = static_cast<std::uint64_t>(frame + 1) * kFramePeriodNs,
                       .luma = frame >= kFirstDipFrame && frame < kDipEndFrame ? kSustainedDip
                                                                               : kMedianTarget});
    }
    const auto stats = meter.Stats();
    EXPECT_FALSE(stats.stayed_in_band);
    EXPECT_GT(stats.median_failures, 0);
    EXPECT_EQ(stats.longest_excursion_frames, 45);
    EXPECT_NEAR(stats.longest_excursion_ms, 1500, 1);
    EXPECT_FLOAT_EQ(stats.min_sample, kSustainedDip);
    EXPECT_FLOAT_EQ(stats.max_sample, kMedianTarget);
}

TEST(CaptureDiagnosticTest, ReportsTrailingUnpairedFrameWithoutFailingPairCoverage) {
    auto hardware = std::make_shared<DiagnosticHardware>();
    constexpr int kPairedFrames = 160;
    constexpr std::uint64_t kTimestampLeadNs = 10'000'000'000ULL;
    hardware->max_frames = {kPairedFrames, kPairedFrames + 1};
    hardware->epoch_ns -= kTimestampLeadNs;
    std::ostringstream output;
    ASSERT_EQ(RunCaptureDiagnostic(hardware, std::chrono::seconds(3), output), 0);
    const auto metrics = output.str();
    EXPECT_NE(metrics.find("steady_pair_coverage_pct=100"), std::string::npos);
    EXPECT_NE(metrics.find("terminal_unpaired1=1"), std::string::npos);
}
}  // namespace sst::capture::test

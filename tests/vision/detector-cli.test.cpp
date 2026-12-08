#include <gtest/gtest.h>

#include <array>
#include <cstdlib>
#include <string>

#include "app/control/cli.hpp"

TEST(DetectorCli, DiagnosticRequiresBothExplicitGateAndEngine) {
    std::string app = "sst_cam_firmware";
    std::string flag = "--detector-diagnostic";
    std::array args{app.data(), flag.data()};
    unsetenv("SST_ENABLE_VISION_DETECTOR");
    unsetenv("SST_DETECTOR_ENGINE");
    auto disabled =
        sst::control::ParseArgs(static_cast<int>(args.size()), args.data(), "dev", "test");
    EXPECT_EQ(disabled.action, sst::control::CliAction::kError);
    setenv("SST_ENABLE_VISION_DETECTOR", "1", 1);
    auto no_engine =
        sst::control::ParseArgs(static_cast<int>(args.size()), args.data(), "dev", "test");
    EXPECT_EQ(no_engine.action, sst::control::CliAction::kError);
    setenv("SST_DETECTOR_ENGINE", "/home/sst/engine.plan", 1);
    auto enabled =
        sst::control::ParseArgs(static_cast<int>(args.size()), args.data(), "dev", "test");
    EXPECT_EQ(enabled.action, sst::control::CliAction::kDetectorDiagnostic);
    unsetenv("SST_ENABLE_VISION_DETECTOR");
    unsetenv("SST_DETECTOR_ENGINE");
}

TEST(DetectorCli, HilRecordRequiresHilAndDetectorGatesAndBoundedDuration) {
    std::string app = "sst_cam_firmware";
    std::string flag = "--hil-record";
    std::string seconds = "600";
    std::array args{app.data(), flag.data(), seconds.data()};
    auto parse = [&] {
        return sst::control::ParseArgs(static_cast<int>(args.size()), args.data(), "dev", "test");
    };
    unsetenv("SST_HIL");
    unsetenv("SST_ENABLE_VISION_DETECTOR");
    unsetenv("SST_DETECTOR_ENGINE");
    EXPECT_EQ(parse().action, sst::control::CliAction::kError);
    setenv("SST_HIL", "1", 1);
    EXPECT_EQ(parse().action, sst::control::CliAction::kError);
    setenv("SST_ENABLE_VISION_DETECTOR", "1", 1);
    setenv("SST_DETECTOR_ENGINE", "/home/sst/engine.plan", 1);
    const auto valid = parse();
    EXPECT_EQ(valid.action, sst::control::CliAction::kHilRecord);
    EXPECT_EQ(valid.diagnostic_seconds, 600);
    seconds = "0";
    EXPECT_EQ(parse().action, sst::control::CliAction::kError);
    seconds = "601";
    EXPECT_EQ(parse().action, sst::control::CliAction::kError);
    seconds = "abc";
    EXPECT_EQ(parse().action, sst::control::CliAction::kError);
    seconds = "5";
    EXPECT_EQ(parse().action, sst::control::CliAction::kHilRecord);
    unsetenv("SST_HIL");
    EXPECT_EQ(parse().action, sst::control::CliAction::kError);
    unsetenv("SST_ENABLE_VISION_DETECTOR");
    unsetenv("SST_DETECTOR_ENGINE");
}

TEST(DetectorCli, StillDiagnosticRequiresGateEngineAndAbsoluteImagePath) {
    std::string app = "sst_cam_firmware";
    std::string flag = "--detector-still";
    std::array args{app.data(), flag.data()};
    unsetenv("SST_ENABLE_VISION_DETECTOR");
    unsetenv("SST_DETECTOR_ENGINE");
    unsetenv("SST_DETECTOR_STILL");
    auto parse = [&] {
        return sst::control::ParseArgs(static_cast<int>(args.size()), args.data(), "dev", "test");
    };
    EXPECT_EQ(parse().action, sst::control::CliAction::kError);
    setenv("SST_ENABLE_VISION_DETECTOR", "1", 1);
    setenv("SST_DETECTOR_ENGINE", "/home/sst/engine.plan", 1);
    EXPECT_EQ(parse().action, sst::control::CliAction::kError);
    setenv("SST_DETECTOR_STILL", "relative.png", 1);
    EXPECT_EQ(parse().action, sst::control::CliAction::kError);
    setenv("SST_DETECTOR_STILL", "/home/sst/positive.png", 1);
    const auto valid = parse();
    EXPECT_EQ(valid.action, sst::control::CliAction::kDetectorStill);
    EXPECT_EQ(valid.detector_still, "/home/sst/positive.png");
    unsetenv("SST_DETECTOR_STILL");
    unsetenv("SST_ENABLE_VISION_DETECTOR");
    unsetenv("SST_DETECTOR_ENGINE");
}

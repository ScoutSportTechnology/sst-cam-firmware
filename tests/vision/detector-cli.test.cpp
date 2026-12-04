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

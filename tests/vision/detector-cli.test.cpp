#include <gtest/gtest.h>

#include <cstdlib>

#include "app/control/cli.hpp"

TEST(DetectorCli, DiagnosticRequiresBothExplicitGateAndEngine) {
    char app[] = "sst_cam_firmware";
    char flag[] = "--detector-diagnostic";
    char* args[]{app, flag};
    unsetenv("SST_ENABLE_VISION_DETECTOR");
    unsetenv("SST_DETECTOR_ENGINE");
    auto disabled = sst::control::ParseArgs(2, args, "dev", "test");
    EXPECT_EQ(disabled.action, sst::control::CliAction::kError);
    setenv("SST_ENABLE_VISION_DETECTOR", "1", 1);
    auto no_engine = sst::control::ParseArgs(2, args, "dev", "test");
    EXPECT_EQ(no_engine.action, sst::control::CliAction::kError);
    setenv("SST_DETECTOR_ENGINE", "/home/sst/engine.plan", 1);
    auto enabled = sst::control::ParseArgs(2, args, "dev", "test");
    EXPECT_EQ(enabled.action, sst::control::CliAction::kDetectorDiagnostic);
    unsetenv("SST_ENABLE_VISION_DETECTOR");
    unsetenv("SST_DETECTOR_ENGINE");
}

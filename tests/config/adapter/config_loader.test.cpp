#include <gtest/gtest.h>
#include <spdlog/spdlog.h>

#include <filesystem>
#include <fstream>
#include <stdexcept>

#include "../../support/temp-dir.hpp"
#include "app/config/services/config_loader/config-loader.hpp"
#include "domain/config/models/config-data.hpp"
#include "domain/config/models/formatter/_fmt.hpp"  // IWYU pragma: keep

namespace fs = std::filesystem;

namespace {
constexpr const char* kConfigDir = "tests/config/config_files";
}  // namespace

TEST(ConfigLoaderTest, LoadAndLog) {
    const fs::path root = fs::path{SST_REPO_ROOT_DIR} / kConfigDir;
    sst::config::app::ConfigLoader loader(root.string(), "json");
    sst::config::ConfigData cfg = loader.get();
    spdlog::info("ConfigData:\n{}", cfg);
}

// R10 / KTD8: after the app-as-source-of-truth refactor, config files are the
// ONLY persistent state. ConfigLoader must yield device identity + lens
// calibration with no database present — nothing seeds it, nothing reads SQLite.
TEST(ConfigLoaderTest, YieldsDeviceIdentityAndCalibrationWithoutDb) {
    const fs::path root = fs::path{SST_REPO_ROOT_DIR} / kConfigDir;
    sst::config::app::ConfigLoader loader(root.string(), "json");
    sst::config::ConfigData cfg = loader.get();

    // Device identity (drives the sst-cam-NNNN BLE name + DeviceInfoResponse).
    EXPECT_TRUE(cfg.device.name.has_value());
    EXPECT_TRUE(cfg.device.model.has_value());
    EXPECT_TRUE(cfg.device.serial_number.has_value());
    EXPECT_EQ(cfg.device.serial_number.value_or(""), "00000001");

    // Lens calibration is present and config-sourced.
    ASSERT_TRUE(cfg.calibration.cameras.has_value());
}

// U3 / R5, R7: the camera's internet uplink (separate from the WiFi-Direct GO)
// loads from uplink.json — ethernet with a static IP, wifi STA with creds.
TEST(ConfigLoaderTest, LoadsUplinkConfig) {
    const fs::path root = fs::path{SST_REPO_ROOT_DIR} / kConfigDir;
    sst::config::app::ConfigLoader loader(root.string(), "json");
    sst::config::ConfigData cfg = loader.get();

    // Ethernet: enabled + static addressing.
    EXPECT_EQ(cfg.uplink.ethernet.enabled, true);
    EXPECT_EQ(cfg.uplink.ethernet.dhcp, false);
    EXPECT_EQ(cfg.uplink.ethernet.address.value_or(""), "10.10.1.30/24");
    EXPECT_EQ(cfg.uplink.ethernet.gateway.value_or(""), "10.10.1.1");
    EXPECT_EQ(cfg.uplink.ethernet.dns.value_or(""), "1.1.1.1");

    // WiFi STA: enabled + creds + DHCP.
    EXPECT_EQ(cfg.uplink.wifi.enabled, true);
    EXPECT_EQ(cfg.uplink.wifi.ssid.value_or(""), "venue-wifi");
    EXPECT_EQ(cfg.uplink.wifi.passphrase.value_or(""), "secretpass");
    EXPECT_EQ(cfg.uplink.wifi.dhcp, true);
}

// First-run self-provisioning: on a fresh device /etc/sst/cam/config is empty.
// ConfigLoader must write built-in default config files and return them rather
// than throwing, so the firmware (and its systemd service) starts out-of-box.
TEST(ConfigLoaderTest, WritesDefaultsWhenFilesMissing) {
    sst::test::TempDir dir("config-defaults");
    const fs::path& root = dir.path();

    sst::config::app::ConfigLoader loader(root.string(), "json");
    sst::config::ConfigData cfg;
    ASSERT_NO_THROW(cfg = loader.get());

    // Defaults were persisted to disk (editable state for later provisioning).
    EXPECT_TRUE(fs::exists(root / "device.json"));
    EXPECT_TRUE(fs::exists(root / "calibration.json"));
    EXPECT_TRUE(fs::exists(root / "storage.json"));
    EXPECT_TRUE(fs::exists(root / "wifi-direct.json"));
    EXPECT_TRUE(fs::exists(root / "uplink.json"));

    // Defaults are sane + parse back through the loader.
    EXPECT_TRUE(cfg.device.name.has_value());
    ASSERT_TRUE(cfg.calibration.cameras.has_value());
    EXPECT_TRUE(cfg.wifi_direct.ssid.has_value());

    // A fresh camera has NO configured uplink — both interfaces default off.
    EXPECT_EQ(cfg.uplink.ethernet.enabled, false);
    EXPECT_EQ(cfg.uplink.wifi.enabled, false);

    // Second load reads the written files unchanged — idempotent, no clobber.
    sst::config::app::ConfigLoader loader2(root.string(), "json");
    sst::config::ConfigData cfg2;
    ASSERT_NO_THROW(cfg2 = loader2.get());
    EXPECT_EQ(cfg2.device.name, cfg.device.name);
    EXPECT_EQ(cfg2.device.pipeline_mode.value_or("manual"), "manual");
}

TEST(ConfigLoaderTest, RejectsUnknownPipelineModeBeforeCaptureStarts) {
    sst::test::TempDir dir("config-pipeline-mode");
    sst::config::app::ConfigLoader defaults(dir.path().string(), "json");
    ASSERT_NO_THROW(defaults.get());
    {
        std::ofstream output(dir.path() / "device.json");
        output << R"({"name":"test","pipeline_mode":"hybrid_fuze"})";
    }
    sst::config::app::ConfigLoader loader(dir.path().string(), "json");
    EXPECT_THROW(loader.get(), std::runtime_error);
}

TEST(ConfigLoaderTest, LoadsHybridFuseModeFromDeviceJson) {
    sst::test::TempDir dir("config-hybrid-mode");
    sst::config::app::ConfigLoader defaults(dir.path().string(), "json");
    ASSERT_NO_THROW(defaults.get());
    {
        std::ofstream output(dir.path() / "device.json");
        output << R"({"name":"test","pipeline_mode":"hybrid_fuse"})";
    }
    sst::config::app::ConfigLoader loader(dir.path().string(), "json");
    EXPECT_EQ(loader.get().device.pipeline_mode.value_or("manual"), "hybrid_fuse");
}

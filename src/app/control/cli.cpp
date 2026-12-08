#include "app/control/cli.hpp"

#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace sst::control {

namespace {

constexpr const char* kUsage = R"(Usage: sst_cam_firmware [OPTIONS]

SST Camera Firmware - Jetson Orin Nano embedded runtime

Options:
  --version             Print version information and exit
  --capture-diagnostic  Run isolated Argus check (gate SST_ENABLE_ARGUS_DIAGNOSTIC=1; optional SST_ARGUS_DIAGNOSTIC_START=dark|bright, SST_ARGUS_DIAGNOSTIC_SECONDS=1..600, SST_ARGUS_DIAGNOSTIC_TARGET=0.30 test-only)
  --detector-diagnostic Run gated 4K30 + TensorRT detector (SST_ENABLE_VISION_DETECTOR=1, SST_DETECTOR_ENGINE=path, SST_DETECTOR_SECONDS=1..600)
  --detector-still     Run gated TensorRT on SST_DETECTOR_STILL=/absolute/image.png (no cameras)
  --hil-record SECONDS  HIL-only dual-camera detector + normal MP4 recorder (SST_HIL=1, detector gate, 1..600)
  -h, --help            Print this help message and exit

Without options, starts the firmware (normal systemd behavior).
)";

auto ParseDiagnosticSeconds(CliResult& result) -> bool {
    const char* seconds = std::getenv("SST_ARGUS_DIAGNOSTIC_SECONDS");
    if (seconds == nullptr) {
        return true;
    }
    const std::string value(seconds);
    int parsed = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (error != std::errc{} || end != value.data() + value.size() || parsed < 1 ||
        parsed > kDefaultDiagnosticSeconds) {
        result.action = CliAction::kError;
        result.error = "sst_cam_firmware: diagnostic seconds must be 1..600\n";
        result.exit_code = 2;
        return false;
    }
    result.diagnostic_seconds = parsed;
    return true;
}

auto ParseDiagnosticTarget(CliResult& result) -> bool {
    const char* target = std::getenv("SST_ARGUS_DIAGNOSTIC_TARGET");
    if (target == nullptr) {
        return true;
    }
    if (std::string(target) != "0.30") {
        result.action = CliAction::kError;
        result.error = "sst_cam_firmware: diagnostic target must be 0.30\n";
        result.exit_code = 2;
        return false;
    }
    result.diagnostic_target = kApprovedDiagnosticTarget;
    return true;
}

auto ParseDetectorDiagnostic(CliResult& result) -> CliResult {
    const char* gate = std::getenv("SST_ENABLE_VISION_DETECTOR");
    const char* engine = std::getenv("SST_DETECTOR_ENGINE");
    if (gate == nullptr || std::string(gate) != "1" || engine == nullptr || *engine == '\0') {
        result.action = CliAction::kError;
        result.error =
            "sst_cam_firmware: detector diagnostic requires SST_ENABLE_VISION_DETECTOR=1 and "
            "SST_DETECTOR_ENGINE\n";
        result.exit_code = 2;
        return result;
    }
    const char* seconds = std::getenv("SST_DETECTOR_SECONDS");
    if (seconds != nullptr) {
        const std::string value(seconds);
        int parsed = 0;
        const auto [end, error] =
            std::from_chars(value.data(), value.data() + value.size(), parsed);
        if (error != std::errc{} || end != value.data() + value.size() || parsed < 1 ||
            parsed > kDefaultDiagnosticSeconds) {
            result.action = CliAction::kError;
            result.error = "sst_cam_firmware: detector seconds must be 1..600\n";
            result.exit_code = 2;
            return result;
        }
        result.diagnostic_seconds = parsed;
    }
    result.action = CliAction::kDetectorDiagnostic;
    return result;
}

auto ParseCaptureDiagnostic(CliResult& result) -> CliResult {
    const char* gate = std::getenv("SST_ENABLE_ARGUS_DIAGNOSTIC");
    if (gate == nullptr || std::string(gate) != "1") {
        result.action = CliAction::kError;
        result.error =
            "sst_cam_firmware: capture diagnostic disabled (set "
            "SST_ENABLE_ARGUS_DIAGNOSTIC=1)\n";
        result.exit_code = 2;
        return result;
    }
    const char* start = std::getenv("SST_ARGUS_DIAGNOSTIC_START");
    if (start != nullptr && std::string(start) != "dark" && std::string(start) != "bright") {
        result.action = CliAction::kError;
        result.error = "sst_cam_firmware: invalid diagnostic start (dark or bright)\n";
        result.exit_code = 2;
        return result;
    }
    if (!ParseDiagnosticSeconds(result) || !ParseDiagnosticTarget(result)) {
        return result;
    }
    result.action = CliAction::kCaptureDiagnostic;
    return result;
}

auto ParseHilRecord(CliResult& result, const std::string& seconds) -> CliResult {
    const char* hil = std::getenv("SST_HIL");
    if (hil == nullptr || std::string(hil) != "1") {
        result.action = CliAction::kError;
        result.error = "sst_cam_firmware: HIL recording disabled (set SST_HIL=1)\n";
        result.exit_code = 2;
        return result;
    }
    result = ParseDetectorDiagnostic(result);
    if (result.action == CliAction::kError) {
        return result;
    }
    int parsed = 0;
    const auto [end, error] =
        std::from_chars(seconds.data(), seconds.data() + seconds.size(), parsed);
    if (error != std::errc{} || end != seconds.data() + seconds.size() || parsed < 1 ||
        parsed > kDefaultDiagnosticSeconds) {
        result.action = CliAction::kError;
        result.error = "sst_cam_firmware: HIL recording seconds must be 1..600\n";
        result.exit_code = 2;
        return result;
    }
    result.diagnostic_seconds = parsed;
    result.action = CliAction::kHilRecord;
    return result;
}

auto ParseDetectorStill(CliResult& result) -> CliResult {
    result = ParseDetectorDiagnostic(result);
    if (result.action == CliAction::kError) {
        return result;
    }
    const char* still = std::getenv("SST_DETECTOR_STILL");
    if (still == nullptr || still[0] != '/') {
        result.action = CliAction::kError;
        result.error =
            "sst_cam_firmware: detector still requires SST_DETECTOR_STILL=/absolute/path\n";
        result.exit_code = 2;
        return result;
    }
    result.detector_still = still;
    result.action = CliAction::kDetectorStill;
    return result;
}

}  // namespace

auto ParseArgs(int argc, char** argv, const std::string& version,
               const std::string& git_sha) -> CliResult {
    CliResult result;

    if (argc == 1) {
        result.action = CliAction::kRunFirmware;
        return result;
    }

    if (argc == 3 && std::string(argv[1]) == "--hil-record") {
        return ParseHilRecord(result, argv[2]);
    }
    if (argc == 2 && std::string(argv[1]) == "--detector-diagnostic") {
        return ParseDetectorDiagnostic(result);
    }
    if (argc == 2 && std::string(argv[1]) == "--detector-still") {
        return ParseDetectorStill(result);
    }
    if (argc == 2 && std::string(argv[1]) == "--capture-diagnostic") {
        return ParseCaptureDiagnostic(result);
    }
    for (int i = 1; i < argc; ++i) {
        if (argc > 2 && (std::string(argv[i]) == "--capture-diagnostic" ||
                         std::string(argv[i]) == "--detector-diagnostic" ||
                         std::string(argv[i]) == "--detector-still" ||
                         std::string(argv[i]) == "--hil-record")) {
            result.action = CliAction::kError;
            result.error = "sst_cam_firmware: diagnostics must be used alone\n";
            result.exit_code = 2;
            return result;
        }
    }

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];

        if (arg == "--version") {
            result.action = CliAction::kPrintVersion;
            result.output = "sst_cam_firmware ";
            result.output += version;
            result.output += " (git ";
            result.output += git_sha;
            result.output += ")";
            result.exit_code = 0;
            return result;
        }

        if (arg == "-h" || arg == "--help") {
            result.action = CliAction::kPrintHelp;
            result.output = kUsage;
            result.exit_code = 0;
            return result;
        }

        // Unknown argument
        result.action = CliAction::kError;
        result.error = "sst_cam_firmware: unrecognized option '" + arg + "'\n" + kUsage;
        result.exit_code = 2;
        return result;
    }

    result.action = CliAction::kRunFirmware;
    return result;
}

}  // namespace sst::control
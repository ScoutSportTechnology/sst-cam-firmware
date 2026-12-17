#include <dlfcn.h>
#include <spdlog/spdlog.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "adapters/capture/frame/argus/direct-capture.hpp"
#include "adapters/capture/frame/gstreamer/gstreamer.hpp"
#include "adapters/control/ble/bluez/bluez-ble-transport.hpp"
#include "adapters/control/network/ip-ethernet-configurator.hpp"
#include "adapters/control/network/ip-route-uplink-probe.hpp"
#include "adapters/control/network/iw-station-rssi-probe.hpp"
#include "adapters/control/network/net-iface.hpp"
#include "adapters/control/network/nmcli-uplink-configurator.hpp"
#include "adapters/control/network/policy-routing.hpp"
#include "adapters/control/network/subprocess.hpp"
#include "adapters/control/system/camera-probe.hpp"
#include "adapters/control/system/gpu-probe.hpp"
#include "adapters/control/system/proc-system-stats.hpp"
#include "adapters/control/system/systemd-notify.hpp"
#include "adapters/control/wifi/wpa_supplicant/dnsmasq-dhcp-server.hpp"
#include "adapters/control/wifi/wpa_supplicant/ip-network-configurator.hpp"
#include "adapters/control/wifi/wpa_supplicant/wpa-wifi-manager.hpp"
#include "adapters/focus/i2c-focuser.hpp"
#include "adapters/network/http/http-download-server.hpp"
#include "adapters/network/json/json-uplink-store.hpp"
#include "adapters/network/monitor/thread-ethernet-carrier-monitor.hpp"
#include "adapters/network/timer/thread-self-revert-timer.hpp"
#include "adapters/overlay/burn/opencv-overlay-burner.hpp"
#include "adapters/overlay/caching/caching-overlay-sink.hpp"
#include "adapters/overlay/cairo/cairo-overlay-renderer.hpp"
#include "adapters/overlay/timeline/filesystem-overlay-timeline-recorder.hpp"
#include "adapters/overlay/timeline/overlay-timeline-loader.hpp"
#include "adapters/processing/opencv/cpu-virtual-camera-renderer.hpp"
#include "adapters/processing/opencv/opencv-postprocessor.hpp"
#include "adapters/processing/opencv/opencv-preprocessor.hpp"
#include "adapters/processing/opencv/opencv-side-by-side-compositor.hpp"
#include "adapters/raw_capture/filesystem-raw-capture-sink.hpp"
#include "adapters/raw_capture/proxy-retention.hpp"
#include "adapters/storage/filesystem/filesystem-disk-guard.hpp"
#include "adapters/storage/gstreamer/gst-continuous-recorder.hpp"
#include "adapters/storage/opencv/opencv-jpeg-encoder.hpp"
#include "adapters/storage/opencv/opencv-thumbnail-writer.hpp"
#include "adapters/streaming/gst_rtmp/gst-rtmp-streamer.hpp"
#include "adapters/streaming/gst_rtsp/gst-rtsp-app-stream-server.hpp"
#include "adapters/vision/domain-director.hpp"
#include "adapters/vision/domain-tracker.hpp"
#include "adapters/vision/rig-estimate-geometry.hpp"
#include "adapters/vision/tensorrt-loader.hpp"
#include "app/capture/services/capture-diagnostic.hpp"
#include "app/config/services/config_loader/config-loader.hpp"
#include "app/control/cli.hpp"
#include "app/control/services/dispatcher/command-dispatcher.hpp"
#include "app/control/services/handlers/active-camera.handler.hpp"
#include "app/control/services/handlers/auto-white-balance.handler.hpp"
#include "app/control/services/handlers/camera-calibration.handler.hpp"
#include "app/control/services/handlers/camera-focus.handler.hpp"
#include "app/control/services/handlers/device.handler.hpp"
#include "app/control/services/handlers/download.handler.hpp"
#include "app/control/services/handlers/export-burn.handler.hpp"
#include "app/control/services/handlers/match-state.handler.hpp"
#include "app/control/services/handlers/match.handler.hpp"
#include "app/control/services/handlers/network.handler.hpp"
#include "app/control/services/handlers/overlay.handler.hpp"
#include "app/control/services/handlers/preview-layout.handler.hpp"
#include "app/control/services/handlers/reboot.handler.hpp"
#include "app/control/services/handlers/recording.handler.hpp"
#include "app/control/services/handlers/session.handler.hpp"
#include "app/control/services/handlers/streaming.handler.hpp"
#include "app/control/services/handlers/thumbnail.handler.hpp"
#include "app/control/services/handlers/wifi-direct.handler.hpp"
#include "app/control/services/live-camera-health.hpp"
#include "app/control/services/startup-preflight.hpp"
#include "app/control/services/telemetry_probe/telemetry-probe.hpp"
#include "app/decision/services/manual_decision/manual-decision.hpp"
#include "app/network/services/connectivity_arbiter/connectivity-arbiter.hpp"
#include "app/network/services/download_server/download-server.hpp"
#include "app/network/services/uplink-manager/uplink-manager.hpp"
#include "app/overlay/services/overlay_controller/overlay-controller.hpp"
#include "app/pipeline/services/orchestrator/pipeline-orchestrator.hpp"
#include "app/pipeline/services/vision-live/vision-live-pipeline.hpp"
#include "app/session/services/session_cleanup/session-cleanup.hpp"
#include "app/session/services/session_manager/session-manager.hpp"
#include "app/storage/services/recording_service/recording-service.hpp"
#include "app/streaming/services/streaming_service/streaming-service.hpp"
#include "app/vision/services/detector-diagnostic.hpp"
#include "app/vision/services/hil-record.hpp"
#include "domain/capture/models/camera-config.hpp"
#include "domain/clock_sync/clock_sync_monitor.hpp"
#include "domain/control/utils/advertised-name.hpp"
#include "domain/decision/models/manual-camera-state.hpp"
#include "domain/focus/models/focus-state.hpp"
#include "domain/processing/models/color-calibration-state.hpp"
#include "domain/processing/models/frame-color-stats.hpp"

namespace sst::paths {

constexpr const char* kConfigDir = "/etc/sst/cam/config";
constexpr const char* kConfigFormat = "json";
constexpr const char* kVideoRootFallback = "/var/lib/sst/cam/videos";
constexpr const char* kThumbnailRootFallback = "/var/lib/sst/cam/thumbnails";

}  // namespace sst::paths

namespace sst::runtime_defaults {

constexpr std::uint16_t kCamera0Index = 0;
constexpr std::uint16_t kCamera1Index = 1;
constexpr std::uint32_t kOverlayWidth = 1920;  // matches postprocess output (kDefaultOutputWidth)
constexpr std::uint32_t kOverlayHeight = 1080;
constexpr std::uint32_t kPreviewPort = 8554;   // RTSP preview (wifi.proto)
constexpr std::uint32_t kDownloadPort = 8080;  // HTTP downloads
constexpr std::uint64_t kDownloadTokenTtlSeconds = 3600;
constexpr std::uint64_t kMillisecondsPerSecond = 1000;
constexpr std::uint64_t kNanosecondsPerMillisecond = 1000000;
constexpr const char* kGroupOwnerIp = "192.168.49.1";
// Bound for the `systemctl reboot` exec — the call returns quickly, but the
// deadline keeps a hung systemd/D-Bus from stalling the dispatcher thread.
constexpr std::chrono::seconds kRebootTimeout{10};
// Self-revert backstop window for a P2P->STA migration (OQ1/KTD5): if the app
// never confirms preview reachability within this window the arbiter restores
// S1. It must be comfortably longer than a normal app probe round-trip (the app
// probe timeout is strictly shorter). Correctness rests on the epoch guard, not
// this value; tune on-metal.
constexpr std::chrono::milliseconds kSelfRevertWindow{20000};

}  // namespace sst::runtime_defaults

namespace {

auto NowMs() -> std::uint64_t {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                          std::chrono::steady_clock::now().time_since_epoch())
                                          .count());
}

auto NowUnixSeconds() -> std::uint64_t {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
                                          std::chrono::system_clock::now().time_since_epoch())
                                          .count());
}

// Wall-clock epoch milliseconds. Distinct from NowMs (monotonic steady_clock,
// used for relative overlay/match durations): this is the absolute Unix-epoch
// timestamp the app decodes for MatchState.updated_at and
// ThumbnailResponse.capture_timestamp, so it must come from system_clock.
auto NowEpochMs() -> std::uint64_t {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                          std::chrono::system_clock::now().time_since_epoch())
                                          .count());
}

}  // namespace

// App-as-source-of-truth firmware: a stateless executor of the sst-cam-proto
// contract. main() wires config + pipeline + the full control plane (BLE
// transport -> proto dispatcher -> session SM + per-concern handlers) and runs
// until terminated.
namespace {
// NOLINTNEXTLINE(readability-function-cognitive-complexity)
auto RunFirmware(const sigset_t& mask) -> int {
    spdlog::set_level(spdlog::level::debug);
    spdlog::info("sst-cam-firmware starting");

    // Clock sync monitor - logs initial state and transitions
    sst::domain::clock_sync::ClockSyncMonitor clock_monitor(
        std::make_unique<sst::domain::clock_sync::SystemClockSyncSource>(),
        [](const std::string& msg) { spdlog::info("{}", msg); });
    clock_monitor.CheckAndLog();

    // ── Config (device identity + lens calibration — the only persistent state) ─
    sst::config::app::ConfigLoader config(sst::paths::kConfigDir, sst::paths::kConfigFormat);
    auto cfg = config.get();
    const bool hybrid_fuse = cfg.device.pipeline_mode.value_or("manual") == "hybrid_fuse";
    const std::filesystem::path video_root =
        cfg.storage.video.value_or(sst::paths::kVideoRootFallback);
    const std::filesystem::path thumbnail_root =
        cfg.storage.thumbnails.value_or(sst::paths::kThumbnailRootFallback);

    // Ensure the storage root exists before anything reads it. Without this,
    // fs::space(video_root) fails on a fresh device (ENOENT) and telemetry reports
    // 0 bytes free/total until the first recording would create it.
    std::error_code video_root_ec;
    std::filesystem::create_directories(video_root, video_root_ec);
    if (video_root_ec) {
        spdlog::warn("could not create storage root {}: {}", video_root.string(),
                     video_root_ec.message());
    }

    // ── Storage (single continuous MP4) ────────────────────────────────
    sst::adapters::storage::FilesystemDiskGuard disk_guard(video_root, cfg.storage.min_free_bytes);
    sst::storage::RecordingService recording_service(
        std::make_unique<sst::adapters::storage::GstContinuousRecorder>(),
        std::make_unique<sst::adapters::storage::OpenCvThumbnailWriter>(), disk_guard);

    // ── Streaming (RTSP preview + RTMP egress) ─────────────────────────
    auto app_stream_server = std::make_unique<sst::adapters::streaming::GstRtspAppStreamServer>();
    sst::streaming::StreamingService streaming_service(std::move(app_stream_server), [] {
        return std::make_unique<sst::adapters::streaming::GstRtmpStreamer>();
    });

    // ── WiFi Direct + DHCP ─────────────────────────────────────────────
    // "auto": detect the interface at runtime (names vary per board —
    // wlP1p1s0 on this Jetson, not wlan0). See ResolveWifiInterface.
    // The `sst-cam-NNNN` name doubles as the P2P SSID postfix, so the WiFi-Direct
    // SSID (`DIRECT-XY-sst-cam-NNNN`) is recognizably the same camera as BLE.
    const std::string advertised_name = sst::control::MakeAdvertisedName(
        sst::control::DeriveUnitNumber(cfg.device.serial_number.value_or("")));
    sst::adapters::control::WpaWifiManager wifi_manager("auto", "/run/wpa_supplicant",
                                                        advertised_name);
    sst::adapters::control::IpNetworkConfigurator network_configurator;
    sst::adapters::control::DnsmasqDhcpServer dhcp_server;

    // Ethernet and STA adapters are owned by the arbiter for boot and runtime
    // selection; UplinkManager is used only for read-only status by the handler.
    sst::adapters::control::NmcliUplinkConfigurator uplink_configurator;
    // Firmware-owned Ethernet (ip/dhclient, out of NetworkManager per U2) — the
    // source of truth for the real static-vs-DHCP mode GetNetworkConfig reports.
    sst::adapters::control::IpEthernetConfigurator ethernet_configurator;
    // Per-interface internet reachability (R7): the real SO_BINDTODEVICE connects
    // run on this probe's OWN background poll thread into a cache, so the streaming
    // handler's egress selection reads it instantly (never an inline connect on the
    // BLE dispatcher). Started here; self-stops in its dtor (declared before
    // telemetry_probe, which borrows it, so it outlives that borrow).
    sst::adapters::control::IpRouteUplinkProbe uplink_probe;
    uplink_probe.Start();
    // Telemetry signals that need a subprocess to read — internet uplink (`ip
    // route`) and WiFi-Direct peer RSSI (`iw`) — are sampled on a background
    // thread, not inline on the BLE dispatcher. A per-telemetry-request fork
    // there risked stalling every BLE command on a hung tool; the handler now
    // reads cached atomics. Declared after uplink_probe (borrows it), torn down
    // before it.
    sst::adapters::control::IwStationRssiProbe wifi_signal_probe;
    sst::control::TelemetryProbe telemetry_probe(uplink_probe, wifi_signal_probe);
    telemetry_probe.Start();
    sst::network::UplinkManager uplink_manager(uplink_configurator, ethernet_configurator);
    sst::adapters::network::JsonUplinkStore uplink_store(std::string(sst::paths::kConfigDir) +
                                                         "/uplink.json");
    // Install the boot egress firewall before arbitration can address Ethernet or
    // the HTTP server can listen. Outlives the arbiter's policy-routing teardown.
    sst::adapters::control::PolicyRouting policy_routing;
    // F2: close the boot exposure window before boot-apply touches Ethernet.
    sst::adapters::control::PolicyRouting::ApplyEgressFirewall();
    const bool network_started = true;

    sst::adapters::raw_capture::FilesystemRawCaptureSink raw_capture_sink(
        cfg.storage.video.value_or(sst::paths::kVideoRootFallback), /*camera_count=*/2);
    // Hybrid has no raw camera tap; do not open empty training-proxy files.
    sst::raw_capture::ProxyOwners proxy_owners(raw_capture_sink, !hybrid_fuse);

    static sst::decision::ManualCameraState manual_camera_state;
    sst::streaming::PreviewLayoutState preview_layout_state;

    // ── Session (lifecycle SM + disconnect cleanup) ────────────────────

    // ── Overlay (scene -> Cairo/Pango RGBA -> caching sink) ────────────
    // The controller renders on change into the caching sink; the pipeline
    // consumer reads the latest RGBA from the same sink and alpha-blends it onto
    // each final BGR frame (CPU composite, single path for all output branches).
    sst::adapters::overlay::CairoOverlayRenderer overlay_renderer;
    sst::adapters::overlay::CachingOverlaySink overlay_sink;
    // Persists the overlay scene timeline beside each L1 recording (#6 F6b) so
    // the overlay can be burned onto the clean recording on demand (F6c).
    sst::adapters::overlay::FilesystemOverlayTimelineRecorder overlay_timeline;
    sst::session::SessionCleanup cleanup(recording_service, streaming_service, proxy_owners,
                                         wifi_manager, dhcp_server, manual_camera_state,
                                         preview_layout_state, overlay_timeline);
    sst::session::SessionManager session_manager(cleanup, std::chrono::steady_clock::now,
                                                 video_root);
    sst::overlay::OverlayController overlay_controller(
        overlay_renderer, overlay_sink,
        sst::common::OutputSize{sst::runtime_defaults::kOverlayWidth,
                                sst::runtime_defaults::kOverlayHeight},
        &overlay_timeline);

    // ── Downloads ──────────────────────────────────────────────────────
    sst::network::DownloadServer download_server(video_root, thumbnail_root, NowUnixSeconds);

    // Training-proxy retention (U7): a detached periodic sweep bounds total proxy
    // footage (the raw__*.mp4 pairs accumulate one per match). Delete-oldest,
    // protected against the actively-writing group (mtime grace inside Sweep) and
    // any historical live download token. Off-thread so it never blocks the BLE
    // surface; a no-op when proxy_max_total_bytes is unset.
    static sst::adapters::raw_capture::ProxyRetention proxy_retention(
        video_root, cfg.storage.proxy_max_total_bytes.value_or(0));
    if (cfg.storage.proxy_max_total_bytes) {
        std::thread([&download_server] {
            constexpr std::chrono::minutes kProxySweepInterval{5};
            for (;;) {
                std::this_thread::sleep_for(kProxySweepInterval);
                proxy_retention.Sweep([&download_server](const std::filesystem::path& file) {
                    return download_server.IsTokened(file);
                });
            }
        }).detach();
    }
    // The HTTP server hands out token-gated byte ranges. Bind on all interfaces
    // (0.0.0.0) rather than the GO IP: that address only exists once a WiFi
    // Direct session is up, and INADDR_ANY still accepts connections on it when
    // it appears. Per-request bearer tokens (not network reachability) gate
    // access; in the field the P2P link is the only active interface.
    sst::adapters::network::HttpDownloadServer http_download_server(
        "0.0.0.0", static_cast<std::uint16_t>(sst::runtime_defaults::kDownloadPort),
        [&download_server](const std::string& token) {
            return download_server.ValidateToken(token);
        },
        [&download_server](const std::string& recording_id) {
            return download_server.ResolveThumbnailPath(recording_id);
        });

    // ── Overlay export (on-demand burn, #6 F6c) ─────────────────────────
    // Burns the recorded overlay timeline onto a clean L1 into a persistent L2
    // in the same match folder, available through the normal recording catalog.
    sst::adapters::overlay::OpenCvOverlayBurner overlay_burner;
    sst::exportjob::ExportJobManager export_manager(
        overlay_burner,
        [&download_server](const std::string& recording_id) {
            return download_server.ResolveRecordingPath(recording_id);
        },
        [](const std::filesystem::path& l1_path) {
            const auto timeline_path =
                l1_path.parent_path() / (l1_path.stem().string() + ".timeline.json");
            return sst::adapters::overlay::LoadOverlayTimeline(timeline_path)
                .value_or(sst::overlay::OverlayTimeline{});
        },
        [&download_server](const std::filesystem::path&, const std::string& recording_id) {
            return download_server.MintToken(recording_id,
                                             sst::runtime_defaults::kDownloadTokenTtlSeconds);
        });

    // ── System stats (telemetry source) ────────────────────────────────
    sst::adapters::control::ProcSystemStats system_stats(video_root);

    // ── Control plane: dispatcher + per-concern handlers ───────────────
    sst::control::CommandDispatcher dispatcher;

    sst::pipeline::ILivePipeline* live_pipeline = nullptr;
    sst::control::StartupPreflight* live_startup = nullptr;
    const auto camera_health = [&live_pipeline, &live_startup, hybrid_fuse](
                                   std::uint32_t index) -> std::optional<sst_cam::CameraHealth> {
        if (live_pipeline == nullptr || live_startup == nullptr) {
            return std::nullopt;
        }
        return sst::control::LiveCameraHealth(*live_pipeline, *live_startup, hybrid_fuse, index);
    };
    const auto components = [&live_startup] {
        return live_startup != nullptr ? live_startup->Components() : sst_cam::DeviceComponents{};
    };
    const auto required_health = [camera_health](std::uint32_t index) {
        return camera_health(index).value_or(sst_cam::CAMERA_HEALTH_UNKNOWN);
    };

    // ★ Extensibility point — one Register() line per concern.
    dispatcher.Register(std::make_shared<sst::control::DeviceHandler>(
        cfg.device, system_stats,
        sst::control::DeviceHandler::Providers{
            .is_recording =
                [&recording_service] {
                    return recording_service.CurrentState() != sst::storage::RecordingState::kIdle;
                },
            .is_streaming =
                [&streaming_service] {
                    return !streaming_service.ListActivePlatformStreams().empty();
                },
            .wifi_state = [&wifi_manager] { return wifi_manager.State(); },
            .internet_reachable =
                [&telemetry_probe] { return telemetry_probe.InternetReachable(); },
            .wifi_signal_dbm = [&telemetry_probe] { return telemetry_probe.WifiSignalDbm(); },
            .camera_health = camera_health,
            .session_phase = [&session_manager] { return session_manager.Phase(); },
            .components = components},
        [](std::uint64_t epoch_ms) {
            timespec time{
                static_cast<time_t>(epoch_ms / sst::runtime_defaults::kMillisecondsPerSecond),
                static_cast<time_t>((epoch_ms % sst::runtime_defaults::kMillisecondsPerSecond) *
                                    sst::runtime_defaults::kNanosecondsPerMillisecond)};
            return clock_settime(CLOCK_REALTIME, &time) == 0;
        }));
    dispatcher.Register(std::make_shared<sst::control::SessionHandler>(
        session_manager, overlay_controller,
        [&] {
            return hybrid_fuse ? std::optional<std::uint32_t>{}
                               : std::optional<std::uint32_t>(manual_camera_state.Get());
        },
        [&preview_layout_state, hybrid_fuse] {
            if (hybrid_fuse) {
                return std::optional<sst_cam::PreviewLayout>{};
            }
            return std::optional<sst_cam::PreviewLayout>(
                preview_layout_state.Get() == sst::streaming::PreviewLayout::kSideBySide
                    ? sst_cam::PREVIEW_LAYOUT_SIDE_BY_SIDE
                    : sst_cam::PREVIEW_LAYOUT_SINGLE);
        },
        camera_health, components));
    auto wifi_direct_handler = std::make_shared<sst::control::WifiDirectHandler>(
        session_manager, wifi_manager, network_configurator, dhcp_server, streaming_service,
        sst::control::PreviewPort{sst::runtime_defaults::kPreviewPort},
        sst::control::DownloadPort{sst::runtime_defaults::kDownloadPort}, required_health);
    dispatcher.Register(wifi_direct_handler);

    sst::adapters::network::ThreadSelfRevertTimer self_revert_timer;
    // Always-on Ethernet-carrier monitor (U4/R20): re-runs LAN-path arbitration on
    // an Ethernet hotplug/unplug INDEPENDENT of the radio mode (the S2 carrier
    // watchdog only arms in kStaOnly). Owns a poll thread off the BLE dispatcher;
    // the arbiter Starts it in its ctor and Stops it in its dtor.
    sst::adapters::network::ThreadEthernetCarrierMonitor ethernet_carrier_monitor;
    // The arbiter borrows the policy routing declared before boot arbitration.
    sst::network::ConnectivityArbiter connectivity_arbiter(
        wifi_manager, uplink_configurator, self_revert_timer, *wifi_direct_handler,
        ethernet_configurator, ethernet_carrier_monitor, policy_routing,
        sst::runtime_defaults::kSelfRevertWindow);
    const auto boot_lan = connectivity_arbiter.SelectBootLanPath(cfg.uplink);
    spdlog::info("networking: boot LAN path={} ready={}", static_cast<int>(boot_lan.path),
                 boot_lan.ok);
    dispatcher.Register(
        std::make_shared<sst::control::OverlayHandler>(session_manager, overlay_controller, NowMs));
    auto match_handler =
        std::make_shared<sst::control::MatchHandler>(session_manager, overlay_controller, NowMs);
    dispatcher.Register(match_handler);
    dispatcher.Register(
        std::make_shared<sst::control::MatchStateHandler>(session_manager, NowEpochMs));
    dispatcher.Register(std::make_shared<sst::control::RecordingHandler>(
        session_manager, recording_service, overlay_timeline, proxy_owners, NowMs,
        required_health));
    dispatcher.Register(std::make_shared<sst::control::StreamingHandler>(
        streaming_service, &uplink_probe, &session_manager, required_health, &proxy_owners));
    dispatcher.Register(std::make_shared<sst::control::DownloadHandler>(
        download_server, sst::runtime_defaults::kGroupOwnerIp, sst::runtime_defaults::kDownloadPort,
        sst::runtime_defaults::kDownloadTokenTtlSeconds));
    dispatcher.Register(std::make_shared<sst::control::ExportBurnHandler>(
        export_manager,
        [&recording_service, &streaming_service] {
            return recording_service.CurrentState() != sst::storage::RecordingState::kIdle ||
                   !streaming_service.ListActivePlatformStreams().empty();
        },
        sst::runtime_defaults::kGroupOwnerIp, sst::runtime_defaults::kDownloadPort));

    // ── BLE transport ──────────────────────────────────────────────────
    // advertised_name computed above (shared with the WiFi-Direct SSID postfix).
    sst::adapters::control::BluezBleTransport ble_transport(advertised_name);
    ble_transport.SetOnCommand(
        [&dispatcher](const sst_cam::Command& cmd) { return dispatcher.Dispatch(cmd); });
    ble_transport.SetOnConnect([&session_manager] { session_manager.OnConnect(); });
    ble_transport.SetOnDisconnect([&session_manager] { session_manager.OnDisconnect(); });

    // ── Pipeline (capture -> preprocess -> buffer -> postprocess -> split) ──
    // The recorder gets the CLEAN post-processed frame; streaming (RTSP + RTMP,
    // which StreamingService fans out internally) gets the overlaid copy. The
    // overlay is composited only on the stream branch inside the consumer, so a
    // recording plays with or without overlays — overlay is burned on demand (#6).

    // Two camera chains (sensor-id 0 and 1). Both run; StaticDecision presents
    // camera 0 full-frame (the intelligence seam), camera 1 ages out unchosen
    // but stays live so raw dual capture can tap it.
    const sst::capture::CameraConfig camera_cfg{};
    const std::string device_model = cfg.device.model.value_or("");
    std::vector<sst::pipeline::CameraChain> camera_chains;
    if (!hybrid_fuse) {
        camera_chains.push_back(sst::pipeline::CameraChain{
            .capture = std::make_unique<sst::capture::GStreamerAdapter>(
                camera_cfg, device_model, sst::runtime_defaults::kCamera0Index),
            .preprocessor = std::make_unique<sst::adapters::processing::OpenCvPreprocessor>()});
        camera_chains.push_back(sst::pipeline::CameraChain{
            .capture = std::make_unique<sst::capture::GStreamerAdapter>(
                camera_cfg, device_model, sst::runtime_defaults::kCamera1Index),
            .preprocessor = std::make_unique<sst::adapters::processing::OpenCvPreprocessor>()});
    }
    // WB magenta-correction gains are env-tunable so the cast can be dialed in
    // on-device without a rebuild (a fixed grey-world gain over/under-shoots per
    // scene). SST_WB_DISABLE turns it off; SST_WB_{R,G,B}GAIN override each gain.
    sst::processing::PostprocessConfig postproc_cfg;
    auto& white_balance = postproc_cfg.color_correction;
    if (std::getenv("SST_WB_DISABLE") != nullptr) {
        white_balance.enabled = false;
    }
    const auto env_gain = [](const char* name, float fallback) {
        const char* value = std::getenv(name);
        if (value == nullptr) {
            return fallback;
        }
        try {
            return std::stof(value);
        } catch (const std::exception&) {
            return fallback;
        }
    };
    white_balance.r_gain = env_gain("SST_WB_RGAIN", white_balance.r_gain);
    white_balance.g_gain = env_gain("SST_WB_GGAIN", white_balance.g_gain);
    white_balance.b_gain = env_gain("SST_WB_BGAIN", white_balance.b_gain);
    spdlog::info("Postprocess WB correction: enabled={} R={:.2f} G={:.2f} B={:.2f}",
                 white_balance.enabled, white_balance.r_gain, white_balance.g_gain,
                 white_balance.b_gain);
    // Live WB calibration state (diagnostic Calibration screen). Seeded from the
    // resolved default/env gains; the postprocessor samples it each frame and the
    // SetCameraCalibration handler writes it, so slider drags retune the preview
    // live. Must outlive the postprocessor (moved into the pipeline below).
    sst::processing::ColorCalibrationState calibration_state(
        {.r = white_balance.r_gain,
         .g = white_balance.g_gain,
         .b = white_balance.b_gain,
         .enabled = white_balance.enabled,
         .saturation = env_gain("SST_SATURATION", sst::processing::kDefaultSaturation),
         .contrast = env_gain("SST_CONTRAST", sst::processing::kDefaultContrast),
         .brightness = env_gain("SST_BRIGHTNESS", sst::processing::kDefaultBrightness)});
    // Motorized-focus VCM driver + shared per-camera focus mode/position (U8/U9).
    // Must outlive the handlers + the AF loop below.
    static sst::adapters::focus::I2cFocuser focuser;
    static sst::focus::FocusState focus_state;

    // Latest pre-correction frame average — auto-white-balance reads it to compute
    // grey-world gains. Must outlive the postprocessor (moved into the pipeline).
    static sst::processing::FrameColorStats frame_color_stats;
    auto postprocessor = std::make_unique<sst::adapters::processing::OpenCvPostprocessor>(
        postproc_cfg, &calibration_state, &frame_color_stats);
    auto decision = std::make_unique<sst::decision::ManualDecision>(manual_camera_state);

    // #6 F6d dual preview: the SetPreviewLayout handler flips preview_layout_state;
    // the pipeline consumer reads it each
    // tick and composites cam0 | cam1 (clean) into the preview stream via the
    // side-by-side compositor. The composite targets the same output canvas as the
    // single stream, so the RTSP encoder caps never change — connected viewers are
    // not dropped on a layout switch.
    sst::adapters::processing::OpenCvSideBySideCompositor side_by_side_compositor(
        sst::runtime_defaults::kOverlayWidth, sst::runtime_defaults::kOverlayHeight);

    std::unique_ptr<sst::pipeline::PipelineOrchestrator> manual_pipeline;
    std::shared_ptr<sst::vision::IDetector> hybrid_detector;
    std::shared_ptr<sst::capture::argus::Hardware> hybrid_hardware;
    std::unique_ptr<sst::capture::argus::DirectCapture> hybrid_capture;
    std::unique_ptr<sst::vision::RigEstimateGeometry> hybrid_geometry;
    std::unique_ptr<sst::vision::DomainTracker> hybrid_tracker;
    std::unique_ptr<sst::vision::DomainDirector> hybrid_director;
    std::unique_ptr<sst::adapters::processing::CpuVirtualCameraRenderer> hybrid_renderer;
    std::unique_ptr<sst::pipeline::VisionLivePipeline> hybrid_pipeline;
    if (hybrid_fuse) {
        const char* engine = std::getenv("SST_DETECTOR_ENGINE");
        if (engine == nullptr || *engine == '\0') {
            throw std::runtime_error("hybrid_fuse requires SST_DETECTOR_ENGINE");
        }
        hybrid_detector = sst::vision::LoadTensorRtDetector(engine);
        if (!hybrid_detector) {
            throw std::runtime_error("hybrid_fuse TensorRT engine load failed");
        }
        hybrid_hardware = sst::capture::argus::MakeArgusHardware();
        hybrid_capture =
            std::make_unique<sst::capture::argus::DirectCapture>(hybrid_hardware, true);
        hybrid_geometry = std::make_unique<sst::vision::RigEstimateGeometry>();
        hybrid_tracker = std::make_unique<sst::vision::DomainTracker>(*hybrid_geometry);
        hybrid_director = std::make_unique<sst::vision::DomainDirector>();
        hybrid_renderer = std::make_unique<sst::adapters::processing::CpuVirtualCameraRenderer>(
            *postprocessor, postproc_cfg.output_width, postproc_cfg.output_height);
        hybrid_pipeline = std::make_unique<sst::pipeline::VisionLivePipeline>(
            *hybrid_capture, *hybrid_detector, *hybrid_tracker, *hybrid_director, *hybrid_renderer,
            recording_service, streaming_service, &overlay_sink, [&session_manager] {
                session_manager.EndSession(sst::session::SessionEndReason::kCameraFailure);
            });
        live_pipeline = hybrid_pipeline.get();
    } else {
        manual_pipeline = std::make_unique<sst::pipeline::PipelineOrchestrator>(
            std::move(camera_chains), std::move(postprocessor), std::move(decision),
            recording_service, streaming_service, sst::pipeline::PipelineConfig{},
            &raw_capture_sink, &overlay_sink, &side_by_side_compositor, &preview_layout_state,
            [&session_manager] {
                session_manager.EndSession(sst::session::SessionEndReason::kCameraFailure);
            });
        live_pipeline = manual_pipeline.get();
    }
    if (!hybrid_fuse) {
        dispatcher.Register(std::make_shared<sst::control::PreviewLayoutHandler>(
            preview_layout_state, sst::runtime_defaults::kOverlayWidth,
            sst::runtime_defaults::kOverlayHeight));
    }
    dispatcher.Register(
        std::make_shared<sst::control::CameraCalibrationHandler>(calibration_state));
    dispatcher.Register(std::make_shared<sst::control::AutoWhiteBalanceHandler>(frame_color_stats,
                                                                                calibration_state));
    dispatcher.Register(std::make_shared<sst::control::CameraFocusHandler>(focuser, focus_state));
    if (!hybrid_fuse) {
        dispatcher.Register(
            std::make_shared<sst::control::ActiveCameraHandler>(manual_camera_state));
    }
    // INV6 / AE7: gate SetNetworkConfig (WiFi passphrase) on an encrypted link.
    // Encryption comes from LINK-LEVEL BONDING (KTD / OQ3): the transport registers
    // a Just Works pairing agent + is Pairable, the app calls createBond before
    // provisioning, and a bonded link encrypts ALL ATT traffic — including the
    // write-without-response command char (so no per-characteristic encrypt flag,
    // which conflicts with the app's chunked write path, is needed). The transport
    // reports the bonded/encrypted state via ILinkSecurity (org.bluez Device1
    // Paired/Bonded); the handler rejects credentials until the link is encrypted.
    dispatcher.Register(std::make_shared<sst::control::NetworkHandler>(
        uplink_manager, uplink_store, cfg.uplink, connectivity_arbiter, ethernet_configurator,
        &ble_transport));
    // Reboot: `systemctl reboot` requires the sst-cam service user to be
    // permitted (polkit / sudoers — provisioned by deploy/install.sh). Run
    // bounded so a hung call can't stall the single dispatcher thread.
    dispatcher.Register(std::make_shared<sst::control::RebootHandler>([] {
        return sst::adapters::control::RunBounded({"systemctl", "reboot"},
                                                  sst::runtime_defaults::kRebootTimeout);
    }));

    // On-demand thumbnail: snapshot the latest pipeline frame + encode to JPEG
    // in memory. Registered here (after the pipeline exists) but before the BLE
    // transport starts, so it's wired by the time a command can arrive.
    sst::adapters::storage::OpenCvJpegEncoder jpeg_encoder;
    dispatcher.Register(
        std::make_shared<sst::control::ThumbnailHandler>(*live_pipeline, jpeg_encoder, NowEpochMs));

    std::array<std::int64_t, 2> camera_probe_ms{};
    sst::control::StartupPreflight startup(
        [&] {
            const auto wifi = sst::adapters::control::DetectWifiStaIface();
            const auto ethernet = sst::adapters::control::DetectWiredIface();
            const auto gpu = sst::adapters::control::GpuAvailable();
            const auto cameras =
                (hybrid_fuse || live_pipeline->IsRunning())
                    ? sst::adapters::control::CameraStatuses{live_pipeline->CameraHealth(0)
                                                                 .value_or(
                                                                     sst_cam::CAMERA_HEALTH_DOWN),
                                                             live_pipeline->CameraHealth(1)
                                                                 .value_or(
                                                                     sst_cam::CAMERA_HEALTH_DOWN)}
                    : sst::adapters::control::ProbeCameras(&camera_probe_ms);
            return sst::control::StartupProbes{
                .camera0 = cameras[0],
                .camera1 = cameras[1],
                .gpu = gpu ? sst_cam::COMPONENT_STATUS_OK : sst_cam::COMPONENT_STATUS_MISSING,
                .wifi = sst::adapters::control::ProbeUplinkHealth(wifi),
                .ethernet = sst::adapters::control::ProbeUplinkHealth(ethernet),
                .bluetooth = sst_cam::COMPONENT_STATUS_DEGRADED,
                .storage = disk_guard.IsWritable() ? sst_cam::COMPONENT_STATUS_OK
                                                   : sst_cam::COMPONENT_STATUS_MISSING,
                .clock_synced = clock_monitor.IsSynced()};
        },
        {.ble =
             [&] {
                 ble_transport.Start();
                 return ble_transport.IsRunning();
             },
         .network = [&] { return network_started; },
         .http = [&] { return http_download_server.Start(); },
         .pipeline = [&] { return live_pipeline->Start(); },
         .require_healthy_cameras = !hybrid_fuse});
    live_startup = &startup;
    startup.Poll();
    auto log_components = [&] {
        const auto status = startup.Components();
        spdlog::info(
            "preflight: camera0={} ({} ms) camera1={} ({} ms) gpu={} wifi={} ethernet={} "
            "bluetooth={} "
            "storage={} clock_synced={} ble={} network={} http={} pipeline={}",
            sst_cam::CameraHealth_Name(startup.CameraHealth(0)), camera_probe_ms[0],
            sst_cam::CameraHealth_Name(startup.CameraHealth(1)), camera_probe_ms[1],
            sst_cam::ComponentStatus_Name(status.gpu()),
            sst_cam::ComponentStatus_Name(status.wifi()),
            sst_cam::ComponentStatus_Name(status.ethernet()),
            sst_cam::ComponentStatus_Name(status.bluetooth()),
            sst_cam::ComponentStatus_Name(status.storage()), status.clock_synced(),
            ble_transport.IsRunning(), network_started, http_download_server.IsRunning(),
            live_pipeline->IsRunning());
    };
    log_components();
    if (startup.TakeReadyNotification()) {
        bool sent = false;
        for (int attempt = 0; attempt < 3 && !sent; ++attempt) {
            if (attempt > 0) {
                std::this_thread::sleep_for(std::chrono::seconds{1});
            }
            sent = sst::adapters::control::NotifySystemd("READY=1");
        }
        if (!sent) {
            spdlog::error("sd_notify: READY=1 failed after 3 attempts; continuing");
        }
    }

    // Drive the display-only match clock at ~1 Hz (the app is still the timing
    // authority; this only advances the on-screen clock between app events).
    // Also poll for clock synchronization state changes.
    std::atomic<bool> clock_running{true};
    std::thread clock_thread([&match_handler, &session_manager, &clock_running, &clock_monitor] {
        clock_monitor.CheckAndLog();  // Initial log
        while (clock_running.load(std::memory_order_relaxed)) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            match_handler->TickClock();
            session_manager.Tick();
            clock_monitor.CheckAndLog();  // Check for sync state changes
        }
    });

    spdlog::info(
        "{}", sst::control::StartupAdvertisingMessage(ble_transport.IsRunning(), advertised_name));

    int signo = 0;
    constexpr auto kRetryInterval = std::chrono::seconds{30};
    constexpr auto kWatchdogInterval = std::chrono::seconds{5};
    std::jthread preflight_thread([&](const std::stop_token& stop) {
        startup.RunPeriodically(stop, kRetryInterval, [&] { log_components(); });
    });
    while (true) {
        timespec wait{.tv_sec = kWatchdogInterval.count(), .tv_nsec = 0};
        signo = sigtimedwait(&mask, nullptr, &wait);
        if (signo == SIGTERM || signo == SIGINT) {
            break;
        }
        sst::adapters::control::NotifySystemd("WATCHDOG=1");
    }
    spdlog::info("signal {} received — shutting down", signo);

    preflight_thread.request_stop();
    preflight_thread.join();
    clock_running.store(false);
    clock_thread.join();
    telemetry_probe.Stop();
    http_download_server.Stop();
    ble_transport.Stop();
    session_manager.EndSession(signo == SIGTERM ? sst::session::SessionEndReason::kShutdown
                                                : sst::session::SessionEndReason::kReboot);
    session_manager.WaitForFinalization();
    live_pipeline->Stop();
    return 0;
}
}  // namespace

// Catch any startup/runtime exception so the failure is LOGGED and the exit is
// clean, instead of a silent std::terminate/abort that systemd merely restarts
// (e.g. a malformed config file, or a subsystem that can't reach its hardware).
// NOLINTNEXTLINE(readability-function-cognitive-complexity)
auto main(int argc, char* argv[]) -> int {
    if (argc == 2 && std::strcmp(argv[1], "--gpu-probe") == 0) {
        return sst::adapters::control::RunGpuProbe();
    }
    if (argc == 3 && std::strcmp(argv[1], "--probe-cameras") == 0 &&
        (std::strcmp(argv[2], "0") == 0 || std::strcmp(argv[2], "1") == 0)) {
        return sst::adapters::control::RunCameraProbe(argv[2][0] - '0');
    }
    // Parse CLI arguments first, before any firmware initialization
    const std::string version = SST_FIRMWARE_VERSION;
    const std::string git_sha = SST_GIT_SHA;
    auto cli_result = sst::control::ParseArgs(argc, argv, version, git_sha);

    if (cli_result.action == sst::control::CliAction::kPrintVersion) {
        std::printf("%s\n", cli_result.output.c_str());
        return cli_result.exit_code;
    }

    if (cli_result.action == sst::control::CliAction::kPrintHelp) {
        std::printf("%s", cli_result.output.c_str());
        return cli_result.exit_code;
    }

    if (cli_result.action == sst::control::CliAction::kError) {
        std::fprintf(stderr, "%s", cli_result.error.c_str());
        return cli_result.exit_code;
    }

    // Operator-only diagnostics must not initialize the normal GStreamer/control plane.
    if (cli_result.action == sst::control::CliAction::kHilRecord) {
        try {
            const char* output = std::getenv("SST_HIL_RECORD_OUTPUT");
            if (output == nullptr || output[0] != '/') {
                throw std::invalid_argument(
                    "HIL recording requires SST_HIL_RECORD_OUTPUT=/absolute/new.mp4");
            }
            auto detector = sst::vision::LoadTensorRtDetector(std::getenv("SST_DETECTOR_ENGINE"));
            return sst::vision::RunHilRecording(sst::capture::argus::MakeArgusHardware(), *detector,
                                                std::chrono::seconds(cli_result.diagnostic_seconds),
                                                output, std::cout);
        } catch (const std::exception& e) {
            spdlog::critical("HIL recording failed: {}", e.what());
            return 1;
        }
    }
    if (cli_result.action == sst::control::CliAction::kDetectorStill) {
        try {
            const auto library_path =
                std::filesystem::read_symlink("/proc/self/exe").parent_path() /
                "libsst_detector_still.so";
            void* library = dlopen(library_path.c_str(), RTLD_NOW | RTLD_LOCAL);
            if (library == nullptr) {
                throw std::runtime_error(std::string("detector still adapter unavailable: ") +
                                         dlerror());
            }
            auto run = reinterpret_cast<int (*)(const char*, const char*, std::ostream*)>(
                dlsym(library, "RunTensorRtStill"));
            if (run == nullptr) {
                dlclose(library);
                throw std::runtime_error("detector still entry point unavailable");
            }
            const int status = run(std::getenv("SST_DETECTOR_ENGINE"),
                                   cli_result.detector_still.c_str(), &std::cout);
            dlclose(library);
            return status;
        } catch (const std::exception& e) {
            spdlog::critical("detector still failed: {}", e.what());
            return 1;
        }
    }
    if (cli_result.action == sst::control::CliAction::kDetectorDiagnostic) {
        try {
            auto detector = sst::vision::LoadTensorRtDetector(std::getenv("SST_DETECTOR_ENGINE"));
            return sst::vision::RunDetectorDiagnostic(
                sst::capture::argus::MakeArgusHardware(), *detector,
                std::chrono::seconds(cli_result.diagnostic_seconds), std::cout);
        } catch (const std::exception& e) {
            spdlog::critical("detector diagnostic failed: {}", e.what());
            return 1;
        }
    }
    if (cli_result.action == sst::control::CliAction::kCaptureDiagnostic) {
        try {
            const auto kDiagnosticDuration = std::chrono::seconds(cli_result.diagnostic_seconds);
            return sst::capture::RunCaptureDiagnostic(sst::capture::argus::MakeArgusHardware(),
                                                      kDiagnosticDuration, std::cout,
                                                      cli_result.diagnostic_target);
        } catch (const std::exception& e) {
            spdlog::critical("capture diagnostic failed: {}", e.what());
            return 1;
        }
    }

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    if (sigprocmask(SIG_BLOCK, &mask, nullptr) != 0) {
        std::fprintf(stderr, "cannot block termination signals before startup\n");
        return 1;
    }
    try {
        return RunFirmware(mask);
    } catch (const std::exception& e) {
        spdlog::critical("sst-cam-firmware: fatal error: {}", e.what());
        return 1;
    } catch (...) {
        spdlog::critical("sst-cam-firmware: fatal error (unknown exception)");
        return 1;
    }
}

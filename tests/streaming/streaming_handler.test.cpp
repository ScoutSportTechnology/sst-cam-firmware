// Streaming control handler (U11, R22). Pure — fake IStreamingService.

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "../support/temp-dir.hpp"
#include "app/control/services/handlers/streaming.handler.hpp"
#include "app/raw_capture/ports/proxy-owners.hpp"
#include "app/session/ports/session-cleanup.hpp"
#include "app/session/services/session_manager/session-manager.hpp"
#include "app/streaming/ports/streaming-service.hpp"
#include "app/streaming/ports/uplink-probe.hpp"
#include "bluetooth.pb.h"
#include "domain/common/models/video-quality.hpp"
#include "domain/network/models/interface-reachability.hpp"
#include "domain/streaming/models/platform-stream-config.hpp"

namespace {

using sst::control::StreamingHandler;
using sst::network::EgressInterface;
using sst::network::InterfaceReachability;
using sst::network::SelectEgress;

class FakeUplinkProbe final : public sst::streaming::IUplinkProbe {
   public:
    auto HasInternetUplink() -> bool override { return has_uplink; }
    auto ReachableInterfaces() -> InterfaceReachability override {
        // Tests exercising per-interface egress selection set `reach` explicitly;
        // otherwise mirror the legacy has_uplink flag (Ethernet reachable when up).
        if (reach.has_value()) {
            return *reach;
        }
        return has_uplink ? InterfaceReachability{.ethernet_wan = true, .wifi_sta = false}
                          : InterfaceReachability{};
    }
    bool has_uplink{true};
    std::optional<InterfaceReachability> reach;
};

class FakeStreaming final : public sst::streaming::IStreamingService {
   public:
    auto StartAppStream(const sst::streaming::AppStreamConfig& /*config*/) -> bool override {
        return true;
    }
    auto StopAppStream() -> bool override { return true; }
    [[nodiscard]] auto IsAppStreamRunning() const -> bool override { return false; }
    auto RebindAppStream(const sst::streaming::AppStreamConfig& /*config*/) -> bool override {
        return true;
    }

    auto StartPlatformStream(const sst::streaming::PlatformStreamConfig& config) -> bool override {
        if (!start_ok) {
            return false;
        }
        last_url = config.url;
        last_width = config.width;
        last_height = config.height;
        last_framerate = config.framerate;
        active = true;
        if (on_start) {
            on_start();
        }
        return true;
    }
    auto StopPlatformStream(std::int64_t /*stream_id*/) -> bool override {
        if (!active) {
            return false;
        }
        active = false;
        return true;
    }
    [[nodiscard]] auto ListActivePlatformStreams() const
        -> std::vector<sst::streaming::ActivePlatformStream> override {
        return active ? std::vector<sst::streaming::ActivePlatformStream>{{1, "egress"}}
                      : std::vector<sst::streaming::ActivePlatformStream>{};
    }

    std::function<void()> on_start;
    bool start_ok{true};
    bool active{false};
    std::string last_url;
    std::int32_t last_width{0};
    std::int32_t last_height{0};
    std::int32_t last_framerate{0};
};

auto StartCmd(const std::string& dest) -> sst_cam::Command {
    sst_cam::Command cmd;
    cmd.set_correlation_id("x");
    auto* control = cmd.mutable_streaming_control();
    control->set_action(sst_cam::STREAMING_START);
    control->set_destination(dest);
    return cmd;
}

auto StopCmd() -> sst_cam::Command {
    sst_cam::Command cmd;
    cmd.set_correlation_id("x");
    cmd.mutable_streaming_control()->set_action(sst_cam::STREAMING_STOP);
    return cmd;
}

auto StartCmdWithQuality(const std::string& dest,
                         const sst::common::VideoQuality& mode) -> sst_cam::Command {
    auto cmd = StartCmd(dest);
    auto* quality = cmd.mutable_streaming_control()->mutable_quality();
    quality->set_width(static_cast<std::uint32_t>(mode.width));
    quality->set_height(static_cast<std::uint32_t>(mode.height));
    quality->set_fps(static_cast<std::uint32_t>(mode.fps));
    return cmd;
}

auto SetConfigCmd(const std::string& custom_url) -> sst_cam::Command {
    sst_cam::Command cmd;
    cmd.set_correlation_id("x");
    cmd.mutable_set_streaming_config()->mutable_config()->set_custom_rtmp_url(custom_url);
    return cmd;
}

// R22: START to the supplied destination; STOP closes it; telemetry reflects it.
TEST(StreamingHandlerTest, StartToDestinationThenStop) {
    FakeStreaming streaming;
    StreamingHandler handler(streaming);

    auto start = handler.Handle(StartCmd("rtmp://ingest.example/live/key"));
    EXPECT_EQ(start.status(), sst_cam::ResponseStatus::OK);
    EXPECT_EQ(streaming.last_url, "rtmp://ingest.example/live/key");
    EXPECT_FALSE(streaming.ListActivePlatformStreams().empty());

    auto stop = handler.Handle(StopCmd());
    EXPECT_EQ(stop.status(), sst_cam::ResponseStatus::OK);
    EXPECT_TRUE(streaming.ListActivePlatformStreams().empty());
}

// An empty destination with no configured fallback is an error.
TEST(StreamingHandlerTest, StartRequiresBothHealthyCamerasButStopRemainsAvailable) {
    FakeStreaming streaming;
    sst_cam::CameraHealth camera1 = sst_cam::CAMERA_HEALTH_UNKNOWN;
    StreamingHandler handler(streaming, nullptr, nullptr, [&](std::uint32_t index) {
        return index == 0 ? sst_cam::CAMERA_HEALTH_OK : camera1;
    });
    for (auto unhealthy : {sst_cam::CAMERA_HEALTH_UNKNOWN, sst_cam::CAMERA_HEALTH_RECOVERING,
                           sst_cam::CAMERA_HEALTH_DOWN}) {
        camera1 = unhealthy;
        EXPECT_EQ(handler.Handle(StartCmd("rtmp://ingest/live/key")).status(),
                  sst_cam::DEVICE_INOPERABLE);
        EXPECT_FALSE(streaming.active);
    }
    camera1 = sst_cam::CAMERA_HEALTH_OK;
    ASSERT_EQ(handler.Handle(StartCmd("rtmp://ingest/live/key")).status(), sst_cam::OK);
    camera1 = sst_cam::CAMERA_HEALTH_DOWN;
    EXPECT_EQ(handler.Handle(StopCmd()).status(), sst_cam::OK);
}

class ProxySink final : public sst::raw_capture::IRawCaptureSink {
   public:
    auto Start(const std::string& group, const std::filesystem::path& dir) -> bool override {
        ++starts;
        last_group = group;
        last_dir = dir;
        if (on_start) {
            on_start();
        }
        return true;
    }
    auto Stop() -> bool override {
        ++stops;
        return true;
    }
    auto PushCamera(std::uint32_t /*camera_index*/,
                    const sst::capture::Frame& /*frame*/) -> void override {}
    [[nodiscard]] auto IsCapturing() const -> bool override { return starts > stops; }
    int starts{0};
    int stops{0};
    std::function<void()> on_start;
    std::string last_group;
    std::filesystem::path last_dir;
};

class Cleanup final : public sst::session::ISessionCleanup {
   public:
    auto FinalizeRecording() -> bool override { return true; }
    auto StopStreaming() -> void override {}
    auto TeardownWifiDirect() -> void override {}
    auto ResetSelections() -> void override {}
};

TEST(StreamingHandlerTest, StreamOnlyStartsProxyAndSurvivesReconnect) {
    constexpr auto kMatch = "01234567-89ab-4cde-8fab-0123456789ab";
    Cleanup cleanup;
    sst::session::SessionManager session(cleanup);
    ASSERT_TRUE(session.OnConnect());
    ASSERT_TRUE(session.OnWifiReady());
    sst::session::SessionConfig config;
    config.match_uuid = kMatch;
    const sst::test::TempDir dir("streaming");
    config.video_output_path = (dir.path() / kMatch / (std::string(kMatch) + ".mp4")).string();
    ASSERT_TRUE(session.ApplySessionConfig(config));
    ProxySink sink;
    sst::raw_capture::ProxyOwners owners(sink);
    FakeStreaming streaming;
    StreamingHandler handler(streaming, nullptr, &session, {}, &owners);

    ASSERT_EQ(handler.Handle(StartCmd("rtmp://ingest/live/key")).status(), sst_cam::OK);
    EXPECT_EQ(sink.starts, 1);
    EXPECT_EQ(sink.last_group, kMatch);
    EXPECT_EQ(sink.last_dir, std::filesystem::path(config.video_output_path).parent_path());
    session.OnDisconnect();
    ASSERT_TRUE(session.OnConnect());
    EXPECT_EQ(sink.stops, 0);
    EXPECT_EQ(handler.Handle(StopCmd()).status(), sst_cam::OK);
    EXPECT_EQ(sink.stops, 1);
}

TEST(StreamingHandlerTest, HybridStreamsWithoutOpeningEmptyRawProxy) {
    constexpr auto kMatch = "01234567-89ab-4cde-8fab-0123456789ab";
    Cleanup cleanup;
    sst::session::SessionManager session(cleanup);
    ASSERT_TRUE(session.OnConnect());
    ASSERT_TRUE(session.OnWifiReady());
    sst::session::SessionConfig config;
    config.match_uuid = kMatch;
    const sst::test::TempDir dir("streaming");
    config.video_output_path = (dir.path() / kMatch / (std::string(kMatch) + ".mp4")).string();
    ASSERT_TRUE(session.ApplySessionConfig(config));
    ProxySink sink;
    sst::raw_capture::ProxyOwners owners(sink, false);
    FakeStreaming streaming;
    StreamingHandler handler(streaming, nullptr, &session, {}, &owners);

    EXPECT_EQ(handler.Handle(StartCmd("rtmp://ingest/live/key")).status(), sst_cam::OK);
    EXPECT_TRUE(streaming.active);
    EXPECT_EQ(sink.starts, 0);
    EXPECT_EQ(handler.Handle(StopCmd()).status(), sst_cam::OK);
    EXPECT_EQ(sink.stops, 0);
}

TEST(StreamingHandlerTest, SessionEndDuringStreamStartDoesNotLeakProxy) {
    constexpr auto kMatch = "01234567-89ab-4cde-8fab-0123456789ab";
    Cleanup cleanup;
    sst::session::SessionManager session(cleanup);
    ASSERT_TRUE(session.OnConnect());
    ASSERT_TRUE(session.OnWifiReady());
    sst::session::SessionConfig config;
    config.match_uuid = kMatch;
    const sst::test::TempDir dir("streaming");
    config.video_output_path = (dir.path() / kMatch / (std::string(kMatch) + ".mp4")).string();
    ASSERT_TRUE(session.ApplySessionConfig(config));
    ProxySink sink;
    sst::raw_capture::ProxyOwners owners(sink);
    FakeStreaming streaming;
    StreamingHandler handler(streaming, nullptr, &session, {}, &owners);
    streaming.on_start = [&] {
        EXPECT_TRUE(session.EndSession(sst::session::SessionEndReason::kAppStop));
        session.WaitForFinalization();
    };

    EXPECT_EQ(handler.Handle(StartCmd("rtmp://ingest/live/key")).status(), sst_cam::ERROR);
    EXPECT_FALSE(streaming.active);
    EXPECT_EQ(sink.starts, 0);
}

TEST(StreamingHandlerTest, NewMatchDuringStreamStartDoesNotClaimItsProxy) {
    constexpr auto kMatchA = "01234567-89ab-4cde-8fab-0123456789ab";
    constexpr auto kMatchB = "fedcba98-7654-4321-8abc-fedcba987654";
    Cleanup cleanup;
    sst::session::SessionManager session(cleanup);
    ASSERT_TRUE(session.OnConnect());
    ASSERT_TRUE(session.OnWifiReady());
    sst::session::SessionConfig match_a;
    match_a.match_uuid = kMatchA;
    const sst::test::TempDir dir("streaming");
    match_a.video_output_path = (dir.path() / kMatchA / (std::string(kMatchA) + ".mp4")).string();
    ASSERT_TRUE(session.ApplySessionConfig(match_a));
    sst::session::SessionConfig match_b;
    match_b.match_uuid = kMatchB;
    match_b.video_output_path = (dir.path() / kMatchB / (std::string(kMatchB) + ".mp4")).string();
    ProxySink sink;
    sst::raw_capture::ProxyOwners owners(sink);
    FakeStreaming streaming;
    StreamingHandler handler(streaming, nullptr, &session, {}, &owners);
    streaming.on_start = [&] {
        EXPECT_TRUE(session.EndSession(sst::session::SessionEndReason::kAppStop));
        session.WaitForFinalization();
        EXPECT_TRUE(session.OnConnect());
        EXPECT_TRUE(session.OnWifiReady());
        EXPECT_TRUE(session.ApplySessionConfig(match_b));
    };

    EXPECT_EQ(handler.Handle(StartCmd("rtmp://ingest/live/key")).status(), sst_cam::ERROR);
    EXPECT_FALSE(streaming.active);
    EXPECT_EQ(sink.starts, 0);
    const auto state = session.Snapshot();
    EXPECT_EQ(state.config ? state.config->match_uuid : "", kMatchB);
    EXPECT_FALSE(state.is_streaming);
}

TEST(StreamingHandlerTest, NewMatchDuringProxyClaimRollsBackWithoutChangingNewMatch) {
    constexpr auto kMatchA = "01234567-89ab-4cde-8fab-0123456789ab";
    constexpr auto kMatchB = "fedcba98-7654-4321-8abc-fedcba987654";
    Cleanup cleanup;
    sst::session::SessionManager session(cleanup);
    ASSERT_TRUE(session.OnConnect());
    ASSERT_TRUE(session.OnWifiReady());
    sst::session::SessionConfig match_a;
    match_a.match_uuid = kMatchA;
    const sst::test::TempDir dir("streaming");
    match_a.video_output_path = (dir.path() / kMatchA / (std::string(kMatchA) + ".mp4")).string();
    ASSERT_TRUE(session.ApplySessionConfig(match_a));
    sst::session::SessionConfig match_b;
    match_b.match_uuid = kMatchB;
    match_b.video_output_path = (dir.path() / kMatchB / (std::string(kMatchB) + ".mp4")).string();
    ProxySink sink;
    sst::raw_capture::ProxyOwners owners(sink);
    FakeStreaming streaming;
    StreamingHandler handler(streaming, nullptr, &session, {}, &owners);
    sink.on_start = [&] {
        EXPECT_TRUE(session.EndSession(sst::session::SessionEndReason::kAppStop));
        session.WaitForFinalization();
        EXPECT_TRUE(session.OnConnect());
        EXPECT_TRUE(session.OnWifiReady());
        EXPECT_TRUE(session.ApplySessionConfig(match_b));
    };

    EXPECT_EQ(handler.Handle(StartCmd("rtmp://ingest/live/key")).status(), sst_cam::ERROR);
    EXPECT_FALSE(streaming.active);
    EXPECT_EQ(sink.starts, 1);
    EXPECT_EQ(sink.stops, 1);
    const auto state = session.Snapshot();
    EXPECT_EQ(state.config ? state.config->match_uuid : "", kMatchB);
    EXPECT_FALSE(state.is_streaming);
}

TEST(StreamingHandlerTest, TimeoutDuringProxyStartRollsBackStreamAndProxy) {
    constexpr auto kMatch = "01234567-89ab-4cde-8fab-0123456789ab";
    Cleanup cleanup;
    std::chrono::steady_clock::time_point now{};
    sst::session::SessionManager session(cleanup, [&] { return now; });
    ASSERT_TRUE(session.OnConnect());
    ASSERT_TRUE(session.OnWifiReady());
    sst::session::SessionConfig config;
    config.match_uuid = kMatch;
    const sst::test::TempDir dir("streaming");
    config.video_output_path = (dir.path() / kMatch / (std::string(kMatch) + ".mp4")).string();
    ASSERT_TRUE(session.ApplySessionConfig(config));
    session.OnDisconnect();
    ProxySink sink;
    sst::raw_capture::ProxyOwners owners(sink);
    FakeStreaming streaming;
    StreamingHandler handler(streaming, nullptr, &session, {}, &owners);
    constexpr auto kDisconnectTimeout = std::chrono::minutes(30);
    sink.on_start = [&] {
        now += kDisconnectTimeout;
        session.Tick();
        session.WaitForFinalization();
    };

    EXPECT_EQ(handler.Handle(StartCmd("rtmp://ingest/live/key")).status(), sst_cam::ERROR);
    EXPECT_FALSE(streaming.active);
    EXPECT_EQ(sink.starts, 1);
    EXPECT_EQ(sink.stops, 1);
}

TEST(StreamingHandlerTest, StreamWithoutMatchConfigCannotStart) {
    Cleanup cleanup;
    sst::session::SessionManager session(cleanup);
    ASSERT_TRUE(session.OnConnect());
    ASSERT_TRUE(session.OnWifiReady());
    ProxySink sink;
    sst::raw_capture::ProxyOwners owners(sink);
    FakeStreaming streaming;
    StreamingHandler handler(streaming, nullptr, &session, {}, &owners);
    EXPECT_EQ(handler.Handle(StartCmd("rtmp://ingest/live/key")).status(), sst_cam::ERROR);
    EXPECT_FALSE(streaming.active);
    EXPECT_EQ(sink.starts, 0);
}

TEST(StreamingHandlerTest, EmptyDestinationErrors) {
    FakeStreaming streaming;
    StreamingHandler handler(streaming);
    auto resp = handler.Handle(StartCmd(""));
    EXPECT_EQ(resp.status(), sst_cam::ResponseStatus::ERROR);
    EXPECT_FALSE(resp.error_message().empty());
}

// U6 / R9: a cloud-stream START with no internet uplink is rejected with a
// clear, actionable message instead of an opaque rtmp failure.
TEST(StreamingHandlerTest, NoUplinkRejectsStartWithClearError) {
    FakeStreaming streaming;
    FakeUplinkProbe probe;
    probe.has_uplink = false;
    StreamingHandler handler(streaming, &probe);

    auto resp = handler.Handle(StartCmd("rtmp://ingest.example/live/key"));
    EXPECT_EQ(resp.status(), sst_cam::ResponseStatus::ERROR);
    EXPECT_NE(resp.error_message().find("uplink"), std::string::npos);
    EXPECT_TRUE(streaming.ListActivePlatformStreams().empty());  // never started
}

// With an uplink up, the START proceeds to the egress.
TEST(StreamingHandlerTest, UplinkUpAllowsStart) {
    FakeStreaming streaming;
    FakeUplinkProbe probe;  // has_uplink defaults true
    StreamingHandler handler(streaming, &probe);

    auto resp = handler.Handle(StartCmd("rtmp://ingest.example/live/key"));
    EXPECT_EQ(resp.status(), sst_cam::ResponseStatus::OK);
    EXPECT_FALSE(streaming.ListActivePlatformStreams().empty());
}

// KTD6: uplink present is necessary, not sufficient. When the uplink gate passes
// but the RTMP egress fails to start (and nothing is already streaming), the
// error is the distinct "egress unreachable" reason, not "already streaming".
TEST(StreamingHandlerTest, UplinkUpButEgressFailsGivesDistinctReason) {
    FakeStreaming streaming;
    streaming.start_ok = false;  // RTMP push fails despite an uplink
    FakeUplinkProbe probe;       // has_uplink defaults true
    StreamingHandler handler(streaming, &probe);

    auto resp = handler.Handle(StartCmd("rtmp://ingest.example/live/key"));
    EXPECT_EQ(resp.status(), sst_cam::ResponseStatus::ERROR);
    EXPECT_NE(resp.error_message().find("egress"), std::string::npos);
    EXPECT_EQ(resp.error_message().find("already streaming"), std::string::npos);
}

// U7 / R7: egress-selection decision (pure). Ethernet-WAN is preferred over STA;
// only-STA selects STA; neither is unavailable.
TEST(StreamingEgressSelectionTest, PrefersEthernetThenStaElseNone) {
    EXPECT_EQ(SelectEgress({.ethernet_wan = true, .wifi_sta = true}),
              EgressInterface::kEthernetWan);
    EXPECT_EQ(SelectEgress({.ethernet_wan = true, .wifi_sta = false}),
              EgressInterface::kEthernetWan);
    EXPECT_EQ(SelectEgress({.ethernet_wan = false, .wifi_sta = true}), EgressInterface::kWifiSta);
    EXPECT_EQ(SelectEgress({.ethernet_wan = false, .wifi_sta = false}), EgressInterface::kNone);
}

// U7 / R7: only STA has internet -> the START is still allowed (egress selects STA).
TEST(StreamingHandlerTest, OnlyStaReachableAllowsStart) {
    FakeStreaming streaming;
    FakeUplinkProbe probe;
    probe.reach = InterfaceReachability{.ethernet_wan = false, .wifi_sta = true};
    StreamingHandler handler(streaming, &probe);

    auto resp = handler.Handle(StartCmd("rtmp://ingest.example/live/key"));
    EXPECT_EQ(resp.status(), sst_cam::ResponseStatus::OK);
    EXPECT_FALSE(streaming.ListActivePlatformStreams().empty());
}

// U7 / R7 / AE6: NEITHER interface reachable -> streaming unavailable with a reason
// distinct from the reachable-but-egress-refused case; nothing is started (and
// recording/preview, not touched here, stay unaffected).
TEST(StreamingHandlerTest, NoInterfaceReachableRejectsWithDistinctReason) {
    FakeStreaming streaming;
    FakeUplinkProbe probe;
    probe.reach = InterfaceReachability{.ethernet_wan = false, .wifi_sta = false};
    StreamingHandler handler(streaming, &probe);

    auto resp = handler.Handle(StartCmd("rtmp://ingest.example/live/key"));
    EXPECT_EQ(resp.status(), sst_cam::ResponseStatus::ERROR);
    EXPECT_NE(resp.error_message().find("any interface"), std::string::npos);
    EXPECT_EQ(resp.error_message().find("egress unreachable"), std::string::npos);
    EXPECT_TRUE(streaming.ListActivePlatformStreams().empty());  // never started
}

// SetStreamingConfig supplies a fallback destination used by a START with no
// explicit destination.
TEST(StreamingHandlerTest, SetConfigProvidesFallbackDestination) {
    FakeStreaming streaming;
    StreamingHandler handler(streaming);

    EXPECT_EQ(handler.Handle(SetConfigCmd("rtmp://fallback/live/abc")).status(),
              sst_cam::ResponseStatus::OK);
    auto start = handler.Handle(StartCmd(""));
    EXPECT_EQ(start.status(), sst_cam::ResponseStatus::OK);
    EXPECT_EQ(streaming.last_url, "rtmp://fallback/live/abc");
}

// STOP with nothing active is an error.
TEST(StreamingHandlerTest, StopWithoutActiveStreamErrors) {
    FakeStreaming streaming;
    StreamingHandler handler(streaming);
    EXPECT_EQ(handler.Handle(StopCmd()).status(), sst_cam::ResponseStatus::ERROR);
}

// U8/R15: a supported stream quality reaches the PlatformStreamConfig, independent
// of the record quality.
TEST(StreamingHandlerTest, SupportedStreamQualityAppliedToConfig) {
    FakeStreaming streaming;
    StreamingHandler handler(streaming);

    const sst::common::VideoQuality kMode{1280, 720, 30};
    auto start = handler.Handle(StartCmdWithQuality("rtmp://ingest/live/k", kMode));
    EXPECT_EQ(start.status(), sst_cam::ResponseStatus::OK);
    EXPECT_EQ(streaming.last_width, kMode.width);
    EXPECT_EQ(streaming.last_height, kMode.height);
    EXPECT_EQ(streaming.last_framerate, kMode.fps);
}

// No quality field → the config keeps its default resolution/fps (1080p30).
TEST(StreamingHandlerTest, MissingStreamQualityKeepsDefault) {
    FakeStreaming streaming;
    StreamingHandler handler(streaming);

    auto start = handler.Handle(StartCmd("rtmp://ingest/live/k"));
    EXPECT_EQ(start.status(), sst_cam::ResponseStatus::OK);
    EXPECT_EQ(streaming.last_width, sst::streaming::kDefaultWidth);
    EXPECT_EQ(streaming.last_height, sst::streaming::kDefaultHeight);
    EXPECT_EQ(streaming.last_framerate, sst::streaming::kDefaultFramerate);
    // The no-quality default MUST be a mode the hardware sustains — otherwise a
    // legitimate quality-less START runs the unsustainable software encode.
    EXPECT_TRUE(
        sst::common::IsSupportedMode({sst::streaming::kDefaultWidth, sst::streaming::kDefaultHeight,
                                      sst::streaming::kDefaultFramerate}));
}

// U8/R16: an unadvertised mode is rejected to the firmware default, never applied.
TEST(StreamingHandlerTest, UnsupportedStreamQualityKeepsDefault) {
    FakeStreaming streaming;
    StreamingHandler handler(streaming);

    const sst::common::VideoQuality kUnadvertised{640, 480, 24};
    auto start = handler.Handle(StartCmdWithQuality("rtmp://ingest/live/k", kUnadvertised));
    EXPECT_EQ(start.status(), sst_cam::ResponseStatus::OK);
    EXPECT_EQ(streaming.last_width, sst::streaming::kDefaultWidth);
    EXPECT_EQ(streaming.last_height, sst::streaming::kDefaultHeight);
    EXPECT_EQ(streaming.last_framerate, sst::streaming::kDefaultFramerate);
}

}  // namespace

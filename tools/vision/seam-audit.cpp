// Offline oracle ablation: score with PlayerMetrics and expose every matched-ID change.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "adapters/vision/replay-split-geometry.hpp"
#include "domain/vision/services/assignment.hpp"
#include "domain/vision/services/evaluation.hpp"
#include "domain/vision/services/tracker.hpp"
#include "vision/ports/camera-geometry.hpp"

namespace {
using namespace sst::vision;
using nlohmann::json;
constexpr float kScale = 7500.0F / 4096.0F;
constexpr float kCameraWidth = 3840.0F;
constexpr float kOffset = 3660.0F;

class AuditGeometry final : public ICameraGeometry {
   public:
    explicit AuditGeometry(bool panorama) : panorama_(panorama) {}
    [[nodiscard]] auto ToPanorama(const Detection& det) const
        -> std::optional<ProjectedDetection> override {
        const auto& b = det.box;
        if (det.camera > 1 || !std::isfinite(b.x) || !std::isfinite(b.y) || !std::isfinite(b.w) ||
            !std::isfinite(b.h) || !std::isfinite(det.confidence) || b.x < 0 || b.y < 0 ||
            b.w <= 0 || b.h <= 0 ||
            b.x + b.w > (panorama_ && det.camera == 0 ? 7500.0F : kCameraWidth) ||
            b.y + b.h > 2160 || det.confidence < 0 || det.confidence > 1) {
            return std::nullopt;
        }
        auto projected = ProjectedDetection{det.camera, det.kind, det.role, b, det.confidence};
        if (det.camera == 1) {
            projected.box.x += kOffset;
        }
        return projected;
    }

   private:
    bool panorama_;
};

auto Box(const json& input) -> DetectionBox {
    return {input.at("x").get<float>(), input.at("y").get<float>(), input.at("w").get<float>(),
            input.at("h").get<float>()};
}

auto Overlap(const DetectionBox& a, const DetectionBox& b) -> double {
    const double w =
        std::max(0.0, static_cast<double>(std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x)));
    const double h =
        std::max(0.0, static_cast<double>(std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y)));
    const double shared = w * h;
    const double area = static_cast<double>(a.w * a.h + b.w * b.h) - shared;
    return area > 0 ? shared / area : 0;
}

auto Visible(const DetectionBox& box, const std::string& variant) -> bool {
    if (variant == "left") {
        return box.x < kCameraWidth && box.x + box.w > 0;
    }
    if (variant == "right") {
        return box.x < 7500 && box.x + box.w > kOffset;
    }
    return true;
}

auto Matches(const std::vector<GroundTruthPerson>& truth,
             const std::vector<Track>& tracks) -> std::vector<std::optional<std::size_t>> {
    std::vector<std::optional<std::size_t>> matched(truth.size());
    if (truth.empty()) {
        return matched;
    }
    const auto count = truth.size();
    std::vector<std::vector<double>> scores(count, std::vector<double>(tracks.size() + count, 0));
    for (std::size_t row = 0; row < count; ++row) {
        for (std::size_t column = 0; column < tracks.size(); ++column) {
            const double iou = Overlap(truth[row].box, tracks[column].box);
            if (tracks[column].kind == DetectionClass::kPerson && iou > 0.5) {
                scores[row][column] = static_cast<double>(count) + 1 + iou;
            }
        }
    }
    const auto assigned = BestAssignment(scores);
    for (std::size_t column = 1; column <= tracks.size(); ++column) {
        const auto row = assigned[column];
        if (row && scores[row - 1][column - 1] > 0) {
            matched[row - 1] = column - 1;
        }
    }
    return matched;
}

auto Metrics(const PlayerMetrics& metrics) -> json {
    return {{"gt_instances", metrics.gt_instances()},
            {"matched_instances", metrics.matched_instances()},
            {"id_switches", metrics.id_switches()},
            {"gt_tracks", metrics.gt_tracks()},
            {"continuity", metrics.has_continuity() ? json(metrics.continuity()) : json(nullptr)}};
}

auto Read(const std::string& line) -> json {
    try {
        return json::parse(line);
    } catch (const json::exception& ex) {
        throw std::invalid_argument(std::string("invalid JSON: ") + ex.what());
    }
}

auto Run(const std::filesystem::path& replay, const std::filesystem::path& truth,
         const std::string& variant) -> json {
    if (variant != "panorama" && variant != "left" && variant != "right" && variant != "split") {
        throw std::invalid_argument("unknown ablation variant");
    }
    std::ifstream source(replay), gt(truth);
    if (!source || !gt) {
        throw std::invalid_argument("cannot open replay or truth");
    }
    std::string record, annotation;
    if (!std::getline(source, record) || !std::getline(gt, annotation)) {
        throw std::invalid_argument("missing headers");
    }
    const auto header = Read(record), gt_header = Read(annotation);
    if ((header.at("schema_version") != 1 && header.at("schema_version") != 2) ||
        (header.at("source") != "oracle" && header.at("source") != "noisy" &&
         header.at("source") != "rf-detr-small-cpu") ||
        gt_header.at("schema_version") != 1 || gt_header.at("frame_width") != 4096 ||
        gt_header.at("frame_height") != 1080) {
        throw std::invalid_argument("unsupported replay or truth");
    }
    AuditGeometry legacy_geometry(variant == "panorama");
    std::optional<ReplaySplitGeometry> split_geometry;
    if (header.at("schema_version") == 2) {
        const auto& metadata = header.at("geometry");
        const auto& cameras = metadata.at("cameras");
        split_geometry.emplace(ReplaySplitMetadata{
            metadata.at("width").get<int>(),
            metadata.at("height").get<int>(),
            metadata.at("max_reprojection_error_px").get<float>(),
            {{{cameras.at(0).at("width").get<int>(), cameras.at(0).at("height").get<int>(),
               cameras.at(0).at("offset_x").get<int>(), cameras.at(0).at("offset_y").get<int>()},
              {cameras.at(1).at("width").get<int>(), cameras.at(1).at("height").get<int>(),
               cameras.at(1).at("offset_x").get<int>(), cameras.at(1).at("offset_y").get<int>()}}},
            header.at("params").value("jitter_px", 0.0F)});
    }
    const ICameraGeometry& geometry = split_geometry
                                          ? static_cast<const ICameraGeometry&>(*split_geometry)
                                          : static_cast<const ICameraGeometry&>(legacy_geometry);
    Tracker tracker(geometry);
    PlayerMetrics full, visible;
    json events = json::array(), trace = json::array();
    std::unordered_map<std::uint64_t, std::pair<std::uint64_t, std::uint64_t>> previous;
    std::unordered_map<std::uint64_t, std::uint64_t> first_output;
    std::optional<std::uint64_t> last_pair, last_timestamp;
    std::size_t frames = 0;
    while (std::getline(source, record)) {
        if (!std::getline(gt, annotation)) {
            throw std::invalid_argument("replay has more pairs than truth");
        }
        const auto row = Read(record), truth_row = Read(annotation);
        const auto pair = row.at("pair_id").get<std::uint64_t>();
        const auto timestamp = row.at("sensor_timestamp_ns").get<std::uint64_t>();
        if (pair != truth_row.at("pair_id") || timestamp != truth_row.at("sensor_timestamp_ns") ||
            (last_pair && pair <= *last_pair) || (last_timestamp && timestamp <= *last_timestamp)) {
            throw std::invalid_argument("replay and truth pairs must match and increase");
        }
        last_pair = pair;
        last_timestamp = timestamp;
        DetectionSet input{
            .pair_id = pair,
            .sensor_timestamp_ns = timestamp,
            .source_id = row.at("source_id").get<std::string>(),
            .inference_latency_ns = row.at("inference_latency_ns").get<std::uint64_t>(),
            .detections = {}};
        if (input.source_id != header.at("source").get<std::string>()) {
            throw std::invalid_argument("replay pair source mismatch");
        }
        for (const auto& item : row.at("detections")) {
            const auto& kind = item.at("class");
            if ((kind != "person" && kind != "ball") || item.at("role") != "unknown") {
                throw std::invalid_argument("expected person or ball detection");
            }
            const auto camera = item.at("camera").get<int>();
            if (camera < 0 || camera > 1) {
                throw std::invalid_argument("invalid camera");
            }
            Detection detection{
                .camera = static_cast<std::uint16_t>(camera),
                .kind = kind == "person" ? DetectionClass::kPerson : DetectionClass::kBall,
                .role = DetectionRole::kUnknown,
                .box = Box(item.at("box")),
                .confidence = item.at("confidence").get<float>()};
            if (!(header.at("schema_version") == 2 ? geometry.ToPanorama(detection)
                                                   : legacy_geometry.ToPanorama(detection))) {
                throw std::invalid_argument("invalid detection geometry");
            }
            input.detections.push_back(detection);
        }
        std::vector<GroundTruthPerson> persons, subset;
        for (const auto& item : truth_row.at("persons")) {
            auto box = Box(item.at("box"));
            box.x *= kScale;
            box.w *= kScale;
            box.y *= 2;
            box.h *= 2;
            const GroundTruthPerson person{item.at("id").get<std::uint64_t>(), box};
            persons.push_back(person);
            if (Visible(box, variant)) {
                subset.push_back(person);
            }
        }
        const auto tracks = tracker.Update(input);
        full.Observe(persons, tracks.persons);
        visible.Observe(subset, tracks.persons);
        const auto matches = Matches(persons, tracks.persons);
        json frame_tracks = json::array();
        for (const auto& track : tracks.persons) {
            first_output.try_emplace(track.id, pair);
            frame_tracks.push_back({{"id", track.id},
                                    {"box",
                                     {{"x", track.box.x},
                                      {"y", track.box.y},
                                      {"w", track.box.w},
                                      {"h", track.box.h}}}});
        }
        trace.push_back(
            {{"pair_id", pair}, {"sensor_timestamp_ns", timestamp}, {"tracks", frame_tracks}});
        for (std::size_t index = 0; index < persons.size(); ++index) {
            if (!matches[index]) {
                continue;
            }
            const auto& person = persons[index];
            const auto& track = tracks.persons[*matches[index]];
            const auto center = person.box.x + person.box.w * 0.5F;
            if (auto found = previous.find(person.id);
                found != previous.end() && found->second.first != track.id) {
                events.push_back(
                    {{"pair_id", pair},
                     {"gt_id", person.id},
                     {"previous_pair_id", found->second.second},
                     {"previous_track_id", found->second.first},
                     {"track_id", track.id},
                     {"new_id_first_output_pair", first_output.at(track.id)},
                     {"old_id_present", std::any_of(tracks.persons.begin(), tracks.persons.end(),
                                                    [&](const Track& candidate) {
                                                        return candidate.id == found->second.first;
                                                    })},
                     {"current_gt_x", center},
                     {"location",
                      center >= kOffset && center <= kCameraWidth ? "seam" : "elsewhere"},
                     {"cause", "unknown/mixed"},
                     {"cause_evidence",
                      "output tracks do not expose association or birth provenance"}});
            }
            previous[person.id] = {track.id, pair};
        }
        ++frames;
    }
    if (std::getline(gt, annotation) || frames == 0 || events.size() != full.id_switches()) {
        throw std::invalid_argument("truth length or switch audit mismatch");
    }
    return {{"frames", frames},
            {"variant", variant},
            {"full", Metrics(full)},
            {"visible", Metrics(visible)},
            {"events", events},
            {"trace", trace},
            {"location_counts",
             {{"seam", std::count_if(events.begin(), events.end(),
                                     [](const json& e) { return e.at("location") == "seam"; })},
              {"elsewhere",
               std::count_if(events.begin(), events.end(),
                             [](const json& e) { return e.at("location") == "elsewhere"; })}}},
            {"cause_counts",
             {{"seam handoff", 0},
              {"close-player swap", 0},
              {"tentative birth", 0},
              {"lost-track expiry", 0},
              {"unknown/mixed", events.size()}}}};
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 5) {
        std::cerr << "usage: sst_vision_seam_audit REPLAY.jsonl GT.jsonl VARIANT OUTPUT.json\n";
        return 2;
    }
    try {
        auto result = Run(argv[1], argv[2], argv[3]);
        std::ofstream output(argv[4]);
        if (!output) {
            throw std::invalid_argument("cannot write output");
        }
        output << result.dump(2) << '\n';
        if (!output) {
            throw std::invalid_argument("cannot finish output");
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "vision seam audit: " << error.what() << '\n';
        return 1;
    }
}

#include "adapters/vision/replay-detector.hpp"

#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <utility>

namespace sst::vision {
namespace {
using nlohmann::json;
constexpr int kWidth = 3840;
constexpr int kHeight = 2160;

auto ParseClass(const std::string& value) -> DetectionClass {
    if (value == "person") {
        return DetectionClass::kPerson;
    }
    if (value == "ball") {
        return DetectionClass::kBall;
    }
    throw std::invalid_argument("unsupported detection class: " + value);
}
auto ParseRole(const std::string& value) -> DetectionRole {
    if (value == "unknown") {
        return DetectionRole::kUnknown;
    }
    if (value == "player") {
        return DetectionRole::kPlayer;
    }
    if (value == "goalkeeper") {
        return DetectionRole::kGoalkeeper;
    }
    if (value == "referee") {
        return DetectionRole::kReferee;
    }
    throw std::invalid_argument("unsupported detection role: " + value);
}
}  // namespace

ReplayDetector::ReplayDetector(std::istream& input) {
    try {
        std::string line;
        if (!std::getline(input, line)) {
            throw std::invalid_argument("missing replay header");
        }
        const auto header = json::parse(line);
        if (header.at("schema_version") != 1 || !header.at("source").is_string() ||
            !header.at("params").is_object() || !header.at("cameras").is_array() ||
            header.at("cameras").size() != 2) {
            throw std::invalid_argument("invalid replay header");
        }
        for (int camera = 0; camera < 2; ++camera) {
            const auto& declared = header.at("cameras").at(camera);
            if (declared.at("id") != camera || declared.at("width") != kWidth ||
                declared.at("height") != kHeight) {
                throw std::invalid_argument("invalid replay camera geometry");
            }
        }
        while (std::getline(input, line)) {
            const auto record = json::parse(line);
            DetectionSet set{
                .pair_id = record.at("pair_id").get<std::uint64_t>(),
                .sensor_timestamp_ns = record.at("sensor_timestamp_ns").get<std::uint64_t>(),
                .source_id = record.at("source_id").get<std::string>(),
                .inference_latency_ns = record.at("inference_latency_ns").get<std::uint64_t>()};
            if (set.source_id != header.at("source").get<std::string>()) {
                throw std::invalid_argument("replay source mismatch");
            }
            for (const auto& item : record.at("detections")) {
                const int camera = item.at("camera").get<int>();
                const auto& box = item.at("box");
                Detection detection{.camera = static_cast<std::uint16_t>(camera),
                                    .kind = ParseClass(item.at("class").get<std::string>()),
                                    .role = ParseRole(item.at("role").get<std::string>()),
                                    .box = {box.at("x").get<float>(), box.at("y").get<float>(),
                                            box.at("w").get<float>(), box.at("h").get<float>()},
                                    .confidence = item.at("confidence").get<float>()};
                const auto& bounds = detection.box;
                if (camera < 0 || camera > 1 || !std::isfinite(bounds.x) ||
                    !std::isfinite(bounds.y) || !std::isfinite(bounds.w) ||
                    !std::isfinite(bounds.h) || bounds.x < 0 || bounds.y < 0 || bounds.w <= 0 ||
                    bounds.h <= 0 || bounds.x + bounds.w > kWidth ||
                    bounds.y + bounds.h > kHeight || !std::isfinite(detection.confidence) ||
                    detection.confidence < 0 || detection.confidence > 1) {
                    throw std::invalid_argument("invalid replay detection geometry or confidence");
                }
                set.detections.push_back(detection);
            }
            if (!sets_.emplace(set.pair_id, std::move(set)).second) {
                throw std::invalid_argument("duplicate replay pair ID");
            }
        }
    } catch (const json::exception& error) {
        throw std::invalid_argument(std::string("invalid replay JSON: ") + error.what());
    }
}

auto ReplayDetector::Submit(std::uint64_t pair_id,
                            const sst::pipeline::FramePair& /*pair*/) -> bool {
    auto found = sets_.find(pair_id);
    if (found == sets_.end()) {
        ++skipped_;
        return false;
    }
    auto set = std::move(found->second);
    sets_.erase(found);
    if (results_) {
        results_(std::move(set));
    }
    return true;
}

}  // namespace sst::vision

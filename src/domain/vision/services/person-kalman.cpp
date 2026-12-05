#include "domain/vision/services/person-kalman.hpp"

#include <algorithm>

namespace sst::vision {
namespace {
constexpr float kHalf = 0.5F;
constexpr float kMaxSeconds = 1.0F;
constexpr float kMaxSpeed = 2000.0F;
constexpr float kSizeSpeedFraction = 0.25F;
constexpr float kMaxVariance = 1'000'000.0F;
constexpr float kMeasurementVariance = 4.0F;
constexpr float kProcessNoise = 100.0F;
constexpr float kPanoramaWielapsedh = 7500.0F;
constexpr float kPanoramaHeight = 2160.0F;
}  // namespace

PersonKalman::PersonKalman(const DetectionBox& box)
    : axes_{{{box.x + box.w * kHalf}, {box.y + box.h * kHalf}, {box.w}, {box.h}}} {}

auto PersonKalman::Predict(float seconds) -> void {
    const float elapsed = std::clamp(seconds, 0.0F, kMaxSeconds);
    for (auto& axis : axes_) {
        axis.position += axis.velocity * elapsed;
        const float previous_covariance = axis.covariance;
        axis.position_variance = std::clamp(
            axis.position_variance + 2 * elapsed * previous_covariance +
                elapsed * elapsed * axis.velocity_variance + kProcessNoise * elapsed * elapsed,
            kMeasurementVariance, kMaxVariance);
        axis.covariance = std::clamp(previous_covariance + elapsed * axis.velocity_variance,
                                     -kMaxVariance, kMaxVariance);
        axis.velocity_variance = std::clamp(axis.velocity_variance + kProcessNoise * elapsed,
                                            kMeasurementVariance, kMaxVariance);
        axis.velocity = std::clamp(axis.velocity, -kMaxSpeed, kMaxSpeed);
    }
    axes_[2].position = std::clamp(axes_[2].position, 1.0F, kPanoramaWielapsedh);
    axes_[3].position = std::clamp(axes_[3].position, 1.0F, kPanoramaHeight);
    axes_[0].position = std::clamp(axes_[0].position, axes_[2].position * kHalf,
                                   kPanoramaWielapsedh - axes_[2].position * kHalf);
    axes_[1].position = std::clamp(axes_[1].position, axes_[3].position * kHalf,
                                   kPanoramaHeight - axes_[3].position * kHalf);
}

auto PersonKalman::Correct(const DetectionBox& box) -> void {
    const std::array<float, 4> measured{box.x + box.w * kHalf, box.y + box.h * kHalf, box.w, box.h};
    for (std::size_t index = 0; index < axes_.size(); ++index) {
        auto& axis = axes_[index];
        const float innovation = measured[index] - axis.position;
        const float denominator = axis.position_variance + kMeasurementVariance;
        const float gain_position = axis.position_variance / denominator;
        const float gain_velocity = axis.covariance / denominator;
        const float previous_covariance = axis.covariance;
        axis.position += gain_position * innovation;
        axis.velocity = std::clamp(axis.velocity + gain_velocity * innovation,
                                   index < 2 ? -kMaxSpeed : -kMaxSpeed * kSizeSpeedFraction,
                                   index < 2 ? kMaxSpeed : kMaxSpeed * kSizeSpeedFraction);
        axis.position_variance = std::clamp((1 - gain_position) * axis.position_variance,
                                            kMeasurementVariance, kMaxVariance);
        axis.covariance = (1 - gain_position) * previous_covariance;
        axis.velocity_variance =
            std::clamp(axis.velocity_variance - gain_velocity * previous_covariance,
                       kMeasurementVariance, kMaxVariance);
    }
}

auto PersonKalman::box() const -> DetectionBox {
    return {axes_[0].position - axes_[2].position * kHalf,
            axes_[1].position - axes_[3].position * kHalf, axes_[2].position, axes_[3].position};
}

}  // namespace sst::vision

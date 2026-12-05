#pragma once

#include <array>

#include "domain/vision/models/detection.hpp"

namespace sst::vision {

// Independent constant-velocity filters for center x/y and width/height.
class PersonKalman {
   public:
    explicit PersonKalman(const DetectionBox& box);
    auto Predict(float seconds) -> void;
    auto Correct(const DetectionBox& box) -> void;
    [[nodiscard]] auto box() const -> DetectionBox;
    [[nodiscard]] auto vx() const -> float { return axes_[0].velocity; }
    [[nodiscard]] auto vy() const -> float { return axes_[1].velocity; }

   private:
    static constexpr float kInitialPositionVariance = 16.0F;
    static constexpr float kInitialVelocityVariance = 250'000.0F;
    struct Axis {
        float position;
        float velocity{0};
        float position_variance{kInitialPositionVariance};
        float covariance{0};
        float velocity_variance{kInitialVelocityVariance};
    };
    std::array<Axis, 4> axes_;
};

}  // namespace sst::vision

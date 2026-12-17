#include "adapters/processing/opencv/cpu-virtual-camera-renderer.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

#include "adapters/processing/opencv/opencv-postprocessor.hpp"

namespace sst::adapters::processing {
namespace {

// NOLINTBEGIN(readability-magic-numbers)
auto Surface(std::uint8_t left, std::uint8_t right) -> sst::capture::VideoSurface {
    auto pixels = std::make_shared<std::vector<std::uint8_t>>(16 * 8 * 3 / 2, 128);
    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 16; ++column) {
            (*pixels)[row * 16 + column] = column < 8 ? left : right;
        }
    }
    sst::capture::VideoSurface surface;
    surface.geometry = {16, 8};
    surface.luma = pixels->data();
    surface.chroma = pixels->data() + 128;
    surface.luma_pitch = 16;
    surface.chroma_pitch = 16;
    surface.owner = pixels;
    return surface;
}

auto CpuCopy(const sst::capture::VideoSurface& surface) -> sst::capture::Frame {
    auto owned = std::make_shared<std::vector<std::uint8_t>>(192);
    const auto* input = static_cast<const std::uint8_t*>(surface.luma);
    std::copy_n(input, 128, owned->data());
    std::copy_n(static_cast<const std::uint8_t*>(surface.chroma), 64, owned->data() + 128);
    sst::capture::Frame frame;
    frame.geometry = surface.geometry;
    frame.planes = {{16, owned->data(), 128}, {16, owned->data() + 128, 64}};
    frame.owner = owned;
    return frame;
}

TEST(CpuVirtualCameraRenderer, ChoosesCameraAndMovesCropWithinIt) {
    OpenCvPostprocessor postprocess({.output_width = 4, .output_height = 2});
    unsigned copies = 0;
    CpuVirtualCameraRenderer renderer(postprocess, 4, 2, [&](const auto& surface) {
        ++copies;
        return CpuCopy(surface);
    });
    sst::pipeline::FramePair pair{Surface(20, 220), Surface(40, 180)};
    const auto left = renderer.Render(pair, {960, 1080, 1920});
    const auto right = renderer.Render(pair, {6500, 1080, 1920});
    ASSERT_TRUE(left);
    ASSERT_TRUE(right);
    const auto left_frame = left.value_or(sst::capture::Frame{});
    const auto right_frame = right.value_or(sst::capture::Frame{});
    EXPECT_EQ(copies, 2);
    EXPECT_EQ(left_frame.geometry.width, 4);
    EXPECT_EQ(right_frame.geometry.height, 2);
    EXPECT_NE(left_frame.planes[0].data[0], right_frame.planes[0].data[0]);
    const auto moved = renderer.Render(pair, {3000, 1080, 960});
    ASSERT_TRUE(moved);
    EXPECT_NE(left_frame.planes[0].data[0],
              moved.value_or(sst::capture::Frame{}).planes[0].data[0]);
    pair = {};
    EXPECT_NE(left_frame.planes[0].data[0], right_frame.planes[0].data[0]);
}

TEST(CpuVirtualCameraRenderer, ClampsOutsideBothViewsAndOverlapPrefersCameraZero) {
    OpenCvPostprocessor postprocess({.output_width = 4, .output_height = 2});
    CpuVirtualCameraRenderer renderer(postprocess, 4, 2, CpuCopy);
    sst::pipeline::FramePair pair{Surface(20, 220), Surface(40, 180)};
    const auto overlap = renderer.Render(pair, {3700, 1080, 1920});
    const auto far_left = renderer.Render(pair, {-500, 1080, 1920});
    const auto far_right = renderer.Render(pair, {8000, 1080, 1920});
    ASSERT_TRUE(overlap);
    ASSERT_TRUE(far_left);
    ASSERT_TRUE(far_right);
    const auto nearby = renderer.Render(pair, {3600, 1080, 1920});
    ASSERT_TRUE(nearby);
    EXPECT_EQ(overlap.value_or(sst::capture::Frame{}).planes[0].data[0],
              nearby.value_or(sst::capture::Frame{}).planes[0].data[0]);
    EXPECT_NE(far_left.value_or(sst::capture::Frame{}).planes[0].data[0],
              far_right.value_or(sst::capture::Frame{}).planes[0].data[0]);
}

TEST(CpuVirtualCameraRenderer, ExposesGpuCopyFailureToPipeline) {
    OpenCvPostprocessor postprocess({.output_width = 4, .output_height = 2});
    CpuVirtualCameraRenderer renderer(postprocess, 4, 2, [](const auto&) -> sst::capture::Frame {
        throw std::runtime_error("GPU transfer failed");
    });
    sst::pipeline::FramePair pair{Surface(20, 220), Surface(40, 180)};
    EXPECT_THROW(renderer.Render(pair, {960, 1080, 1920}), std::runtime_error);
}

TEST(CpuVirtualCameraRenderer, RejectsInvalidPoseAndMissingPlanes) {
    OpenCvPostprocessor postprocess({.output_width = 4, .output_height = 2});
    CpuVirtualCameraRenderer renderer(postprocess, 4, 2, CpuCopy);
    sst::pipeline::FramePair pair{Surface(20, 220), Surface(40, 180)};
    EXPECT_FALSE(renderer.Render(pair, {960, 1080, 0}));
    EXPECT_FALSE(renderer.Render(pair, {960, 1080, std::numeric_limits<float>::infinity()}));
    pair.cam0.luma = nullptr;
    EXPECT_FALSE(renderer.Render(pair, {960, 1080, 1920}));
}
// NOLINTEND(readability-magic-numbers)
}  // namespace
}  // namespace sst::adapters::processing

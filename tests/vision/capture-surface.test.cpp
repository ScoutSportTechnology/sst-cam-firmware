#include <gtest/gtest.h>

#include <cstdint>

#include "adapters/capture/frame/argus/direct-capture.hpp"

TEST(CaptureSurface, SampleCarriesCudaPitchedPlanesForDetectorCopy) {
    constexpr int kPitch = 4096;
    std::uint8_t luma = 0;
    std::uint8_t chroma = 0;
    sst::capture::argus::Sample sample;
    sample.luma_plane = &luma;
    sample.chroma_plane = &chroma;
    sample.luma_pitch = kPitch;
    sample.chroma_pitch = kPitch;
    EXPECT_NE(sample.luma_plane, nullptr);
    EXPECT_EQ(sample.chroma_pitch, kPitch);
}

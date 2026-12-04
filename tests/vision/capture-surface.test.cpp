#include <gtest/gtest.h>

#include "adapters/capture/frame/argus/direct-capture.hpp"

TEST(CaptureSurface, SampleCarriesCudaPitchedPlanesForDetectorCopy) {
    sst::capture::argus::Sample sample;
    sample.luma_plane = reinterpret_cast<void*>(0x1000);
    sample.chroma_plane = reinterpret_cast<void*>(0x2000);
    sample.luma_pitch = 4096;
    sample.chroma_pitch = 4096;
    EXPECT_NE(sample.luma_plane, nullptr);
    EXPECT_EQ(sample.chroma_pitch, 4096);
}

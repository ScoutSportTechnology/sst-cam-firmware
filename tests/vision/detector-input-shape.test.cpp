#include "adapters/vision/detector-input-shape.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <stdexcept>

TEST(DetectorInputShape, AcceptsOnlyStaticBatchTwoSquare512Or640) {
    EXPECT_EQ(sst::vision::DetectorInputSide({2, 3, 512, 512}), 512);
    EXPECT_EQ(sst::vision::DetectorInputSide({2, 3, 640, 640}), 640);
    for (const std::array<std::int64_t, 4> shape : {
             std::array<std::int64_t, 4>{1, 3, 640, 640},
             {4, 3, 512, 512},
             {-1, 3, 640, 640},
             {2, 1, 640, 640},
             {2, 3, 640, 512},
             {2, 3, 768, 768},
             {2, 3, -1, -1},
         }) {
        EXPECT_THROW((void)sst::vision::DetectorInputSide(shape), std::invalid_argument);
    }
}

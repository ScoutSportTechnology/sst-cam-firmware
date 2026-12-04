#include "app/vision/services/detector-minute-counts.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <sstream>

TEST(DetectorMinuteCounts, ReportsCompletedAndPartialMinutesIncludingZeroDetections) {
    using namespace std::chrono_literals;
    sst::vision::DetectorMinuteCounts counts;
    counts.Record(0s, 2);
    counts.Record(59s, 3);
    counts.Record(60s, 4);
    counts.Record(120s, 1);
    std::ostringstream output;
    counts.Write(125s, output);
    EXPECT_EQ(output.str(),
              "detector_minute minute=1 detections=5 partial=false\n"
              "detector_minute minute=2 detections=4 partial=false\n"
              "detector_minute minute=3 detections=1 partial=true\n");

    std::ostringstream empty;
    sst::vision::DetectorMinuteCounts{}.Write(60s, empty);
    EXPECT_EQ(empty.str(), "detector_minute minute=1 detections=0 partial=false\n");
}

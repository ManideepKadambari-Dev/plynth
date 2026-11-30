#pragma once

#include <opencv2/core.hpp>

#include "plynth/core/Plan.h"

#include <optional>
#include <string>

namespace plynth {

// A straight wall piece in image pixels, as the opening step sees it. axis 0 runs along x, axis 1 along y.
// The centre line is at cross position c0 + slope * (along - a0).
struct WallFrame {
    int axis = 0;
    double thickness = 0.0;
    double a0 = 0.0;
    double c0 = 0.0;
    double slope = 0.0;

    double crossAt(double a) const { return c0 + slope * (a - a0); }
};

// What a closed gap in a wall is. For a door, hingeAtLow says the hinge is at the end of the gap with the
// smaller coordinate along the wall, and side is +1 when the leaf opens toward larger cross coordinates, -1
// toward smaller ones. fill names a registered opening fill when the symbol shows one, for example
// "sliding_door".
struct GapClass {
    OpeningType type = OpeningType::Plain;
    bool hingeAtLow = true;
    double side = 1.0;
    std::optional<std::string> fill;
};

// Looks at the thin ink (everything drawn that is thinner than a wall) inside a gap from g0 to g1 along the
// wall and says what it is:
// - a door when a leaf line stands square to the wall at one end and is about as long as the gap is wide, or
//   a quarter circle of that radius starts at one end (the end and side are reported);
// - a window when two or more thin lines run the whole gap inside the wall thickness;
// - a sliding door when two thin panels lie on different sides of the wall centre, each covering part of the
//   gap, together all of it, and overlapping in the middle;
// - otherwise a plain opening.
GapClass classifyGap(const cv::Mat& thin, const WallFrame& wall, double g0, double g1);

}

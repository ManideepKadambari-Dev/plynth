#pragma once

#include "NotedScope.h"

#include "plynth/core/Geometry.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

// Where the pattern of a material starts on the faces of a whole building. It runs on round corners and from floor to
// floor, from the lowest floor up, so a plan of a few floors alone would start it elsewhere.
namespace plynth {

// A straight line faces stand on, looking one way: u = along . p + offset.
struct FaceLine {
    Vec2 along;
    double across = 0.0;
    double offset = 0.0;
    bool known = false;
};

// The lines, and the u of every edge of each ring by the ring's place and its points.
struct FaceLines {
    std::vector<FaceLine> lines;
    std::map<std::pair<std::string, std::vector<double>>, std::vector<double>> rings;
};

using FaceLineScope = NotedScope<FaceLines>;

}

#pragma once

#include "NativeScene.h"

#include <array>
#include <string>
#include <vector>

namespace plynth {

// 0.7.0. Finds faces of a built building that lie in the same plane, face the same way and cover the same ground, in
// two different parts. Such faces flicker through each other when drawn (z-fighting) in the 3D view and in an engine.
struct OverlapOptions {
    double tolerance = 0.002;       // metres: planes closer than this count as one plane
    double minArea = 0.0005;        // square metres: smaller overlaps are ignored
    std::vector<std::string> skipKinds{"collision", "light", "marker", "item"};
    std::size_t maxPairs = 50;      // pairs listed, largest first
};

struct OverlapPair {
    std::string objectA;
    std::string kindA;
    std::string objectB;
    std::string kindB;
    double area = 0.0;              // square metres of overlap in total
    double height = 0.0;            // metres, the plane's z for a horizontal pair, else its offset
    bool horizontal = false;
    std::array<double, 3> normal{0.0, 0.0, 1.0}; // the way the overlapping faces look
    long long faces = 0;            // overlapping triangle pairs
    std::array<double, 6> bounds{1e300, 1e300, 1e300, -1e300, -1e300, -1e300}; // metres: min x y z, max x y z of the overlapping faces
};

struct OverlapReport {
    long long triangles = 0;
    long long overlapping = 0;      // triangle pairs that overlap
    double area = 0.0;
    std::vector<OverlapPair> pairs; // largest first, at most maxPairs
    std::vector<std::pair<std::string, double>> kindPairs; // "kindA + kindB" and its area, largest first
};

OverlapReport findOverlaps(const NativeScene& scene, const OverlapOptions& options = {});

}

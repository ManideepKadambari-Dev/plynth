#pragma once

#include "plynth/core/native/NativeMesh.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <stop_token>
#include <vector>

// Makes a mesh with fewer triangles that looks the same (issue 354). Not a public header.
namespace plynth::meshreduce {

// One mesh in metres. Every list that is not empty has one entry for each point. Points that are equal in everything are
// one corner; points at one place that differ in anything are a seam or a hard edge, which keeps its line.
struct Input {
    std::vector<Float3> positions;
    std::vector<Float3> normals;
    std::vector<std::vector<Float2>> uvs;
    std::vector<Float4> tangents;
    std::vector<std::vector<Float4>> colours;
    std::vector<std::uint32_t> parts; // which surface a point belongs to; the border between two surfaces stays in place
    std::vector<std::uint32_t> indices;
};

struct Limits {
    double distance = 0.00015;  // metres the surface may move, held both ways
    double normalDegrees = 4.0; // how far the shading may turn
    double uvShift = 0.0005;    // metres a texture may slide over the surface
};

struct Output {
    bool stopped = false;               // the stop token ended it
    bool reduced = false;               // false: keep the mesh as it was
    std::vector<std::uint32_t> indices; // triangles over the input's own points, in the order of the input's triangles
    std::size_t folds = 0;              // triangles that face away from the shading of a corner
    std::size_t sourceFolds = 0;        // the same in the input
    double worst = 0.0;                 // metres, the farther of the two ways
};

// Reduces a mesh. The same input always gives the same output, whatever the number of threads, which only help to measure.
// Points are only ever left out, never moved, so everything a kept point carries is unchanged. progress gets 0 to 1.
Output reduce(const Input& input, const Limits& limits, unsigned threads = 1, const std::function<void(double)>& progress = {},
              const std::stop_token& stop = {});

// The farthest that points spread over the triangles of one surface lie from the other surface, in metres.
double farthestFrom(const std::vector<Float3>& points, const std::vector<std::uint32_t>& surface, const std::vector<std::uint32_t>& other);

}

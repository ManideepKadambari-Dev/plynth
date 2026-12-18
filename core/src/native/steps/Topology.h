#pragma once

#include "StepKit.h"

namespace plynth::nativekit {

// A mesh seen by position: corners at the same place share one welded point, so faces know their neighbours.
struct Topology {
    std::vector<std::uint32_t> weld; // position index to welded point
    std::vector<Vec3> points;
    std::vector<Tri> tris;           // welded points of every triangle, in index order
    std::vector<Vec3> normals;       // unit normal of every triangle, zero for a degenerate one
    std::vector<std::string> slots;  // slot of every triangle
};

Topology makeTopology(const NativeMesh& mesh, double tolerance = 1e-5);

// Groups triangles into planar regions: neighbours that share an edge, have the same slot and lie in one plane
// (cosine of the angle between normals at least cosLimit). With uvSource, neighbours must also have one UV map.
// Returns the region number of every triangle, counted from 0.
std::vector<std::uint32_t> planarRegions(const Topology& topology, const NativeMesh* uvSource = nullptr,
                                         double cosLimit = 1.0 - 1e-6);

// The UV at a position inside a triangle is gradientU . position + offsetU, and the same for v.
struct UvPlane {
    Vec3 gradientU;
    Vec3 gradientV;
    double offsetU = 0.0;
    double offsetV = 0.0;
    bool valid = false;
};

UvPlane uvPlaneOf(Vec3 a, Vec3 b, Vec3 c, Float2 ua, Float2 ub, Float2 uc);

inline Float2 uvAt(const UvPlane& plane, Vec3 p) {
    return {static_cast<float>(dot(plane.gradientU, p) + plane.offsetU), static_cast<float>(dot(plane.gradientV, p) + plane.offsetV)};
}

bool sameUvPlane(const UvPlane& a, const UvPlane& b, double tolerance = 1e-4);

}

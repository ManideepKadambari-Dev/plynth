#pragma once

#include "plynth/core/BuildGeometry.h"
#include "plynth/core/native/NativeBuild.h"
#include "plynth/core/native/NativeMesh.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Plain arithmetic on world points, in plynth so that it is found for Vec3.
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }

namespace nativekit {

// Small pieces the cut, shape, UV, bevel, normal, collision, lightmap and LOD steps share. Nothing here touches the
// registry.

using Tri = std::array<std::uint32_t, 3>;

// Triangulates a polygon with holes (ear clipping with hole bridges). rings[0] is the outline, the rest are holes;
// the winding of each is fixed inside. The result indexes the points of all rings one after the other and every
// triangle runs anticlockwise in the (x, y) plane.
std::vector<Tri> triangulate(const std::vector<std::vector<Vec2>>& rings);

// Signed area of a ring, positive anticlockwise.
double ringArea(const std::vector<Vec2>& ring);

inline double dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double length(Vec3 a) { return std::sqrt(dot(a, a)); }
inline Vec3 normalized(Vec3 a) {
    const double n = length(a);
    return n > 1e-300 ? Vec3{a.x / n, a.y / n, a.z / n} : Vec3{};
}

inline Float3 toFloat(Vec3 a) { return {static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z)}; }
inline Vec3 toVec(Float3 a) { return {a.x, a.y, a.z}; }

// Triangles gathered per slot, as three points each, in the order slots were first used.
class Soup {
public:
    void triangle(Vec3 a, Vec3 b, Vec3 c, std::string_view slot);
    // Two triangles (a, b, c) and (a, c, d).
    void quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, std::string_view slot);
    bool empty() const;
    std::size_t triangles() const;
    // The mesh, with flat normals and no UVs. Every triangle has three points of its own.
    NativeMesh take(std::string name);

    struct Run {
        std::string slot;
        std::vector<Vec3> points;
    };
    std::vector<Run>& runs() { return runs_; }
    const std::vector<Run>& runs() const { return runs_; }

private:
    std::vector<Run> runs_;
};

// A planar polygon with holes in 3D, as the triangles of a Soup. normalHint says which side faces out: the face is
// made to look toward it. The rings are three dimensional points on one plane.
void addPlanar(Soup& soup, const std::vector<Vec3>& outline, const std::vector<std::vector<Vec3>>& holes, Vec3 normalHint,
               std::string_view slot);

// Appends a mesh's triangles, with slots, to a Soup.
void appendMesh(Soup& soup, const NativeMesh& mesh);

// Flat normal of a triangle.
Vec3 triangleNormal(Vec3 a, Vec3 b, Vec3 c);

// Looks up a floor's index by id in a plan, or -1.
int floorIndex(const BuildPlan& plan, const Id& floor);

// Records a worker problem on the context for a step.
void report(NativeBuildContext& context, std::string_view step, std::string code, BuildSeverity severity,
            std::string message, const Id& floor, const Id& object);

// The first work object of a kind with an id, or null.
NativeWorkObject* findObject(NativeBuildContext& context, std::string_view kind, const Id& id);

// A stop was asked for.
inline bool stopped(const NativeBuildContext& context) { return context.stop.stop_requested(); }

// Works out each triangle's slot run again after the triangles were reordered or removed. triangleSlots holds a slot
// name per triangle, in index order.
void rebuildSubmeshes(NativeMesh& mesh, const std::vector<std::string>& triangleSlots);

// Slot name of every triangle, in index order.
std::vector<std::string> triangleSlots(const NativeMesh& mesh);

// Bounding box of a mesh.
void computeBounds(NativeMesh& mesh);

}

}

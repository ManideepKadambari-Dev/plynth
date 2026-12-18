#pragma once

#include "plynth/core/BuildGeometry.h"
#include "plynth/core/Geometry.h"
#include "plynth/core/Trim.h"

#include <array>
#include <cmath>
#include <vector>

namespace plynth::nativegeo {

// Small vector helpers for the native build. Metres, double precision.

inline Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 scale(Vec3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double length(Vec3 a) { return std::sqrt(dot(a, a)); }

// The unit vector, or the zero vector when the length is below 1e-12.
inline Vec3 normalized(Vec3 a)
{
    const double n = length(a);
    return n < 1e-12 ? Vec3{} : scale(a, 1.0 / n);
}

// The area of a ring seen from +Z, positive when anticlockwise.
double ringArea(const std::vector<Vec2>& ring);

// The Newell normal of a ring of points (not unit, its length is twice the area), pointing the way the ring runs
// anticlockwise.
Vec3 newellNormal(const std::vector<Vec3>& ring);

// Triangles that fill a polygon with holes, as index triples over the outline's points followed by each hole's.
// Every triangle runs anticlockwise whatever order the rings came in. Ear clipping with the holes bridged to the
// outline, in double precision from the first point. A degenerate polygon gives as many triangles as can be made.
std::vector<std::array<int, 3>> triangulate(const std::vector<Vec2>& outline, const std::vector<std::vector<Vec2>>& holes);

// The same for a planar polygon in 3D: the points are laid on the plane of normal (the Newell normal of the outline
// when normal is zero) and triangles run anticlockwise seen from the side the normal points to.
std::vector<std::array<int, 3>> triangulate(const std::vector<Vec3>& outline, const std::vector<std::vector<Vec3>>& holes,
                                            Vec3 normal = {});

// A point as the given ring with repeated and closing points taken out (points closer than tolerance to the one
// before, and a last point equal to the first).
std::vector<Vec2> cleanRing(const std::vector<Vec2>& ring, double tolerance = 1e-9);
std::vector<Vec3> cleanRing(const std::vector<Vec3>& ring, double tolerance = 1e-9);

// One face of a swept profile: its points in order (anticlockwise seen from outside) and a UV for each, in metres.
struct SweepFace {
    std::vector<Vec3> ring;
    std::vector<Vec2> uvs;
};

// A swept profile as an indexed mesh: points, faces as point indices and one UV per face corner.
struct SweepMeshData {
    std::vector<Vec3> vertices;
    std::vector<std::vector<std::size_t>> faces;
    std::vector<std::vector<Vec2>> uvs;
};

// The mesh of a sweep as sweep_mesh.py makes it. False when the sweep is not usable.
bool sweepMesh(const Sweep& sweep, SweepMeshData& out);

// Works out the quads and end caps of a sweep, the way the Blender build makes them (slivers cut into shorter pieces,
// faces pointing outward, u along the path and v round the profile). False when the sweep is not usable (fewer than
// two sections, fewer than three points, unequal sections or numbers that are not finite).
bool sweepFaces(const Sweep& sweep, std::vector<SweepFace>& out);

}

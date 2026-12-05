#pragma once

#include "plynth/core/Roofs.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

// The lift of upturned eaves (EaveLift.h) as a height added at each point of the plan, shared by the lift itself and
// by the rafters that follow a lifted underside (Rafters.h).
namespace plynth::eaves {

// The size of the grid the lifted faces are cut on. A side of 0.25 m over the square root of two, so no piece is
// longer than 0.25 m along an edge in any direction.
inline constexpr double kEaveGrid = 0.175;

// A roof face that is not upright, seen from above: its rings on the plan and the plane it lies in.
struct FacePlane {
    std::vector<std::vector<Vec2>> rings; // the outline first, then the holes
    Vec3 origin;
    double gx = 0.0; // how much the height grows per metre in x
    double gy = 0.0; // and in y

    // The height of the plane over a point.
    double height(Vec2 p) const { return origin.z + gx * (p.x - origin.x) + gy * (p.y - origin.y); }

    // Says whether a point lies inside the face seen from above (holes left out).
    bool contains(Vec2 p) const
    {
        bool inside = false;
        for (const std::vector<Vec2>& ring : rings) {
            const std::size_t n = ring.size();
            for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
                const Vec2& a = ring[i];
                const Vec2& b = ring[j];
                if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) inside = !inside;
            }
        }
        return inside;
    }
};

// The area vector of a ring of points (Newell), pointing the way the ring looks.
inline Vec3 turningOf(const std::vector<Vec3>& ring)
{
    Vec3 sum;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec3& a = ring[i];
        const Vec3& b = ring[(i + 1) % ring.size()];
        sum.x += (a.y - b.y) * (a.z + b.z);
        sum.y += (a.z - b.z) * (a.x + b.x);
        sum.z += (a.x - b.x) * (a.y + b.y);
    }
    return sum;
}

// Says whether a face stands upright, so it has no height over the plan.
inline bool isUpright(const RoofFace& face)
{
    const Vec3 n = turningOf(face.outline);
    const double size = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    return face.outline.size() < 3 || !(size > 0.0) || std::fabs(n.z) < 1e-6 * size;
}

// The plane of a face that is not upright. Empty for one that stands upright.
inline std::optional<FacePlane> facePlane(const RoofFace& face)
{
    if (isUpright(face)) return std::nullopt;
    const Vec3 n = turningOf(face.outline);
    FacePlane plane;
    plane.origin = face.outline.front();
    plane.gx = -n.x / n.z;
    plane.gy = -n.y / n.z;
    std::vector<Vec2> outline;
    for (const Vec3& p : face.outline) outline.push_back({p.x, p.y});
    plane.rings.push_back(std::move(outline));
    for (const std::vector<Vec3>& hole : face.holes) {
        std::vector<Vec2> ring;
        for (const Vec3& p : hole) ring.push_back({p.x, p.y});
        plane.rings.push_back(std::move(ring));
    }
    return plane;
}

// The planes of the faces of one part of a roof, in face order.
inline std::vector<FacePlane> planesOf(const std::vector<RoofFace>& faces, RoofPart part)
{
    std::vector<FacePlane> out;
    for (const RoofFace& face : faces) {
        if (face.part != part) continue;
        if (std::optional<FacePlane> plane = facePlane(face)) out.push_back(std::move(*plane));
    }
    return out;
}

// The first plane that holds a point, or null.
inline const FacePlane* planeAt(const std::vector<FacePlane>& planes, Vec2 p)
{
    for (const FacePlane& plane : planes) {
        if (plane.contains(p)) return &plane;
    }
    return nullptr;
}

class EaveField {
public:
    // Works out which eaves edges lift and where, from a section's input and the faces its type built. Empty when
    // the lift is 0, the type does not use it, or no edge is an eave.
    EaveField(const RoofInput& input, const std::vector<RoofFace>& faces);

    // Says whether nothing is lifted anywhere.
    bool empty() const { return edges_.empty(); }

    // The metres a point of the plan rises.
    double at(Vec2 p) const;

    // Says whether any corner or the middle of grid cell (i, j) rises, so the faces over it are cut finer.
    bool cellActive(std::int64_t i, std::int64_t j) const;

private:
    struct Edge {
        Vec2 a;
        Vec2 along;         // unit, from a toward b
        Vec2 in;            // unit, into the roof
        double length = 0.0;
        double curve = 0.0; // metres of the edge the lift curves over at each lifted end
        bool liftA = false;
        bool liftB = false;
        Vec2 inBefore;      // into the roof across the edge before a
        Vec2 inAfter;       // into the roof across the edge after b
    };

    std::vector<Edge> edges_;
    double lift_ = 0.0;
    double fade_ = 1.0;
    mutable std::map<std::pair<std::int64_t, std::int64_t>, bool> cells_;
};

}

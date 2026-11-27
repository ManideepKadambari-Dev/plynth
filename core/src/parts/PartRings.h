#pragma once

#include "plynth/core/BuildGeometry.h"
#include "plynth/core/BuildParts.h"
#include "plynth/core/Geometry.h"
#include "plynth/core/Storeys.h"

#include "ClipperInclude.h"
#include "PlanRingClean.h"
#include "RingClean.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace plynth::parts {

// Ring tools the site and foundation makers share: plan outlines as Clipper paths and back, and plan pieces in
// world coordinates.

inline constexpr double kTurnTolerance = 1e-12; // how near zero a cross product counts as a straight line

// Which side of the line from p to q the point r is on: above zero to the left.
inline double sideOf(Vec2 p, Vec2 q, Vec2 r)
{
    return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x);
}

// Says whether r lies on the segment from p to q, given that the three are on one line.
inline bool onSegment(Vec2 p, Vec2 q, Vec2 r)
{
    return r.x >= std::min(p.x, q.x) - 1e-12 && r.x <= std::max(p.x, q.x) + 1e-12 && r.y >= std::min(p.y, q.y) - 1e-12 &&
           r.y <= std::max(p.y, q.y) + 1e-12;
}

// Says whether the segments from a to b and from c to d cross or touch.
inline bool segmentsMeet(Vec2 a, Vec2 b, Vec2 c, Vec2 d)
{
    const double s1 = sideOf(a, b, c);
    const double s2 = sideOf(a, b, d);
    const double s3 = sideOf(c, d, a);
    const double s4 = sideOf(c, d, b);
    if (((s1 > kTurnTolerance && s2 < -kTurnTolerance) || (s1 < -kTurnTolerance && s2 > kTurnTolerance)) &&
        ((s3 > kTurnTolerance && s4 < -kTurnTolerance) || (s3 < -kTurnTolerance && s4 > kTurnTolerance))) {
        return true;
    }
    if (std::fabs(s1) <= kTurnTolerance && onSegment(a, b, c)) return true;
    if (std::fabs(s2) <= kTurnTolerance && onSegment(a, b, d)) return true;
    if (std::fabs(s3) <= kTurnTolerance && onSegment(c, d, a)) return true;
    if (std::fabs(s4) <= kTurnTolerance && onSegment(c, d, b)) return true;
    return false;
}

// Says whether two edges that share a point fold back over each other there.
inline bool foldsBack(Vec2 into, Vec2 corner, Vec2 out)
{
    const Vec2 a{corner.x - into.x, corner.y - into.y};
    const Vec2 b{out.x - corner.x, out.y - corner.y};
    return std::fabs(a.x * b.y - a.y * b.x) <= kTurnTolerance && a.x * b.x + a.y * b.y < 0.0;
}

// Says whether an outline is a simple polygon with an area: no edge crosses or touches another.
inline bool simpleOutline(const std::vector<Vec2>& points)
{
    const std::vector<Vec2> ring = detail::withoutRepeats(points);
    const std::size_t n = ring.size();
    if (n < 3 || std::fabs(signedArea(ring)) <= 1e-9) return false;
    for (std::size_t i = 0; i < n; ++i) {
        const Vec2 a = ring[i];
        const Vec2 b = ring[(i + 1) % n];
        if (foldsBack(a, b, ring[(i + 2) % n])) return false;
        for (std::size_t j = i + 2; j < n; ++j) {
            if (i == 0 && j == n - 1) continue;
            if (segmentsMeet(a, b, ring[j], ring[(j + 1) % n])) return false;
        }
    }
    return true;
}

// A plan outline as points.
inline std::vector<Vec2> pointsOf(const std::vector<PlanXY>& outline)
{
    std::vector<Vec2> out;
    for (const PlanXY& p : outline) out.push_back({p.x, p.y});
    return out;
}

// A ring as a Clipper path, turned left.
inline Clipper2Lib::PathD leftPath(const std::vector<Vec2>& ring)
{
    Clipper2Lib::PathD path;
    for (const Vec2& p : ring) path.emplace_back(p.x, p.y);
    if (ringAreaOf(ring) < 0.0) std::reverse(path.begin(), path.end());
    return path;
}

// A ring as a Clipper path, turned right, for a hole.
inline Clipper2Lib::PathD rightPath(const std::vector<Vec2>& ring)
{
    Clipper2Lib::PathD path = leftPath(ring);
    std::reverse(path.begin(), path.end());
    return path;
}

// The pieces of paths as tidied rings.
inline std::vector<RingPiece> piecesOf(const Clipper2Lib::PathsD& paths)
{
    std::vector<RingPiece> out;
    for (const RingPiece& read : piecesByTurning(paths)) {
        for (RingPiece& piece : tidyPiece(read)) out.push_back(std::move(piece));
    }
    return out;
}

// A piece as paths: its outline, then its holes.
inline Clipper2Lib::PathsD pathsOf(const RingPiece& piece)
{
    Clipper2Lib::PathsD out;
    out.push_back(leftPath(piece.outline));
    for (const std::vector<Vec2>& hole : piece.holes) out.push_back(rightPath(hole));
    return out;
}

// Plan areas as paths: each outline, then its holes.
inline Clipper2Lib::PathsD pathsOf(const std::vector<PlanArea>& areas)
{
    Clipper2Lib::PathsD out;
    for (const PlanArea& area : areas) {
        out.push_back(leftPath(area.outline));
        for (const std::vector<Vec2>& hole : area.holes) out.push_back(rightPath(hole));
    }
    return out;
}

// The area paths cover, in square metres.
inline double areaOf(const Clipper2Lib::PathsD& paths)
{
    return std::fabs(Clipper2Lib::Area(paths));
}

// A plan ring in world X and Y, keeping its turning direction.
inline std::vector<Vec2> worldRing(const std::vector<Vec2>& ring)
{
    std::vector<Vec2> out;
    for (auto it = ring.rbegin(); it != ring.rend(); ++it) out.push_back(planToWorld(*it));
    return out;
}

// A plan piece as a world polygon.
inline WorldPolygon worldPolygon(const RingPiece& piece)
{
    WorldPolygon polygon;
    polygon.outline = worldRing(piece.outline);
    for (const std::vector<Vec2>& hole : piece.holes) polygon.holes.push_back(worldRing(hole));
    return polygon;
}

// A world polygon as a flat face at height z, facing up.
inline PartFace flatFace(const WorldPolygon& polygon, double z, const std::string& slot)
{
    PartFace face;
    for (const Vec2& p : polygon.outline) face.outline.push_back({p.x, p.y, z});
    for (const std::vector<Vec2>& hole : polygon.holes) {
        std::vector<Vec3> ring;
        for (const Vec2& p : hole) ring.push_back({p.x, p.y, z});
        face.holes.push_back(std::move(ring));
    }
    face.slot = slot;
    return face;
}

}

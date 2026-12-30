#include "PartShapes.h"

#include "../NativeGeometry.h"
#include "parts/PartGeometry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <utility>

namespace plynth::nativecollision {

namespace {

using nativegeo::add;
using nativegeo::cleanRing;
using nativegeo::cross;
using nativegeo::dot;
using nativegeo::length;
using nativegeo::newellNormal;
using nativegeo::normalized;
using nativegeo::scale;
using nativegeo::sub;
namespace pg = partgeometry;

constexpr double kPlateThickness = 0.02; // metres a plate reaches behind its face
constexpr double kLeastArea = 1e-5;      // square metres; smaller pieces are left out
constexpr double kLeastHeight = 1e-4;
constexpr double kSmallHole = 0.3;       // a round hole no larger than this is cut as the square round it
constexpr double kShallow = 0.02;        // how deep a hollow of a profile may be and still be filled
constexpr std::size_t kMostRingPoints = 32;

// An outline less its holes as convex pieces, each anticlockwise. A small round hole, such as the one of a lamp, is cut
// as the square round it: the piece count stays low and the hole stays open.
std::vector<std::vector<Vec2>> convexAreas(const std::vector<Vec2>& given, const std::vector<std::vector<Vec2>>& holes)
{
    const std::vector<Vec2> outline = cleanRing(given);
    if (outline.size() < 3 || !(std::fabs(ringAreaOf(outline)) >= kLeastArea)) return {};
    Clipper2Lib::PathsD cuts;
    for (const std::vector<Vec2>& hole : holes) {
        const std::vector<Vec2> ring = cleanRing(hole);
        if (ring.size() < 3) continue;
        cuts.push_back(pg::pathOf(pg::anticlockwise(ring)));
        double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
        for (const Vec2& p : ring) {
            x0 = std::min(x0, p.x);
            x1 = std::max(x1, p.x);
            y0 = std::min(y0, p.y);
            y1 = std::max(y1, p.y);
        }
        if (ring.size() > 4 && x1 - x0 <= kSmallHole && y1 - y0 <= kSmallHole) {
            cuts.push_back(pg::pathOf({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}));
        }
    }
    WorldPolygon polygon;
    if (cuts.empty()) {
        polygon.outline = pg::anticlockwise(outline);
    } else {
        const Clipper2Lib::PathsD left =
            clipped(Clipper2Lib::ClipType::Difference, Clipper2Lib::PathsD{pg::pathOf(pg::anticlockwise(outline))}, cuts);
        // convexPieces counts crossings over all rings, so the pieces and holes that are left need no sorting.
        for (const Clipper2Lib::PathD& path : left) {
            std::vector<Vec2> ring = ringOfPath(path);
            if (ring.size() < 3 || std::fabs(ringAreaOf(ring)) < 1e-9) continue;
            if (polygon.outline.empty()) polygon.outline = std::move(ring);
            else polygon.holes.push_back(std::move(ring));
        }
    }
    std::vector<std::vector<Vec2>> out;
    for (std::vector<Vec2>& piece : convexPieces(polygon)) {
        if (ringAreaOf(piece) >= kLeastArea) out.push_back(std::move(piece));
    }
    return out;
}

// Adds a face as plates that reach a little behind it, cut round its holes.
void addPlates(const PartFace& face, std::vector<std::vector<Vec3>>& hulls)
{
    const std::vector<Vec3> outline = cleanRing(face.outline);
    if (outline.size() < 3) return;
    const Vec3 normal = normalized(newellNormal(outline));
    if (!(length(normal) >= 0.5)) return;
    // Along the longest edge, so a rectangle gives one plate however it is turned.
    Vec3 along{};
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Vec3 edge = sub(outline[(i + 1) % outline.size()], outline[i]);
        if (length(edge) > length(along)) along = edge;
    }
    const Vec3 u = normalized(sub(along, scale(normal, dot(along, normal))));
    if (!(length(u) >= 0.5)) return;
    const Vec3 v = cross(normal, u);
    const Vec3 origin = outline.front();
    const auto flat = [&](const std::vector<Vec3>& ring) {
        std::vector<Vec2> out;
        out.reserve(ring.size());
        for (const Vec3& p : ring) out.push_back({dot(sub(p, origin), u), dot(sub(p, origin), v)});
        return out;
    };
    std::vector<std::vector<Vec2>> holes;
    for (const std::vector<Vec3>& hole : face.holes) holes.push_back(flat(hole));
    for (const std::vector<Vec2>& piece : convexAreas(flat(outline), holes)) {
        std::vector<Vec3> hull;
        for (const double depth : {0.0, kPlateThickness}) {
            for (const Vec2& p : piece) {
                const Vec3 onFace = add(origin, add(scale(u, p.x), scale(v, p.y)));
                hull.push_back(sub(onFace, scale(normal, depth)));
            }
        }
        hulls.push_back(std::move(hull));
    }
}

// The points of the convex ring round a set of points, by index, anticlockwise.
std::vector<std::size_t> ringRound(const std::vector<Vec2>& points)
{
    std::vector<std::size_t> order(points.size());
    std::iota(order.begin(), order.end(), std::size_t(0));
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return points[a].x < points[b].x || (points[a].x == points[b].x && points[a].y < points[b].y);
    });
    if (order.size() < 3) return order;
    std::vector<std::size_t> ring;
    const auto grow = [&](std::size_t next, std::size_t floor) {
        while (ring.size() >= floor + 2 && pg::turnOf(points[ring[ring.size() - 2]], points[ring.back()], points[next]) <= 1e-12) {
            ring.pop_back();
        }
        ring.push_back(next);
    };
    for (const std::size_t i : order) grow(i, 0);
    const std::size_t lower = ring.size() - 1;
    for (std::size_t k = order.size() - 1; k-- > 0;) grow(order[k], lower);
    ring.pop_back();
    return ring;
}

// A profile as groups of its points, each group convex: all of it when its hollows are shallow, else its triangles.
std::vector<std::vector<std::size_t>> profileGroups(const std::vector<Vec3>& section)
{
    const Vec3 normal = normalized(newellNormal(section));
    if (!(length(normal) >= 0.5)) return {};
    const Vec3 axis = std::fabs(normal.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0};
    const Vec3 u = normalized(cross(axis, normal));
    const Vec3 v = cross(normal, u);
    std::vector<Vec2> flat;
    for (const Vec3& p : section) flat.push_back({dot(sub(p, section.front()), u), dot(sub(p, section.front()), v)});
    if (std::fabs(ringAreaOf(flat)) < 1e-8) return {};
    std::vector<std::size_t> round = ringRound(flat);
    if (round.size() < 3) return {};
    double hollow = 0.0;
    for (const Vec2& p : flat) {
        double nearest = 1e300;
        for (std::size_t i = 0; i < round.size(); ++i) {
            nearest = std::min(nearest, distanceToSegmentOf(p, flat[round[i]], flat[round[(i + 1) % round.size()]]));
        }
        hollow = std::max(hollow, nearest);
    }
    if (hollow > kShallow) {
        std::vector<std::vector<std::size_t>> out;
        for (const std::array<int, 3>& t : nativegeo::triangulate(flat, {})) {
            const std::size_t a = static_cast<std::size_t>(t[0]), b = static_cast<std::size_t>(t[1]), c = static_cast<std::size_t>(t[2]);
            if (std::fabs(pg::turnOf(flat[a], flat[b], flat[c])) < 1e-7) continue;
            out.push_back({a, b, c});
        }
        return out;
    }
    if (round.size() > kMostRingPoints) {
        std::vector<std::size_t> fewer;
        for (std::size_t i = 0; i < kMostRingPoints; ++i) fewer.push_back(round[i * round.size() / kMostRingPoints]);
        round = std::move(fewer);
    }
    return {round};
}

}

void addSweepShape(const Sweep& sweep, std::vector<std::vector<Vec3>>& hulls)
{
    const std::size_t n = sweep.sections.size();
    if (n < 2) return;
    const std::size_t count = sweep.sections.front().size();
    if (count < 3) return;
    const std::size_t straight = sweep.closed && n > 2 ? n : n - 1;
    for (std::size_t i = 0; i < straight; ++i) {
        const std::vector<Vec3>& a = sweep.sections[i];
        const std::vector<Vec3>& b = sweep.sections[(i + 1) % n];
        if (a.size() != count || b.size() != count) continue;
        double reach = 0.0;
        for (std::size_t k = 0; k < count; ++k) reach = std::max(reach, length(sub(b[k], a[k])));
        if (!(reach > 1e-4)) continue;
        for (const std::vector<std::size_t>& group : profileGroups(a)) {
            std::vector<Vec3> hull;
            for (const std::size_t k : group) hull.push_back(a[k]);
            for (const std::size_t k : group) hull.push_back(b[k]);
            hulls.push_back(std::move(hull));
        }
    }
}

void addPartShape(const BuildPart& part, std::vector<CollisionPiece>& pieces, std::vector<std::vector<Vec3>>& hulls)
{
    for (const PartPrism& prism : part.prisms) {
        if (!(prism.top - prism.bottom > kLeastHeight)) continue;
        for (std::vector<Vec2>& ring : convexAreas(prism.outline, prism.holes)) {
            pieces.push_back({std::move(ring), prism.bottom, prism.top});
        }
    }
    for (const PartFace& face : part.faces) addPlates(face, hulls);
    for (const PartSweep& sweep : part.sweeps) addSweepShape(sweep.sweep, hulls);
}

}

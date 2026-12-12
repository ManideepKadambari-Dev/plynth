#include "plynth/core/BuildGeometry.h"

#include "BandOutline.h"
#include "RingClean.h"

#include "plynth/core/Facade.h"
#include "plynth/core/OpeningAssets.h"
#include "plynth/core/OpeningShapes.h"
#include "plynth/core/Openings.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/SplitLevels.h"
#include "plynth/core/Storeys.h"
#include "plynth/core/WallGeometry.h"
#include "plynth/core/WallSlope.h"

#include "ClipperInclude.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <numbers>
#include <string>
#include "plynth/core/Columns.h"

namespace plynth {

namespace {

constexpr int kPrecision = 8;

// Points closer than this are the same point.
constexpr double kClose = 1e-6;

// How far from half the thickness an edge may lie and still be a face of a wall's band.
constexpr double kFaceTolerance = 1e-3;

// Distances that differ by less than this are equal when choosing between walls.
constexpr double kTie = 1e-9;

// A room's floor area rings, used to tell which room an edge looks into.
struct RoomArea {
    Id id;
    std::vector<std::vector<Vec2>> rings; // plan coordinates
};

// What the wall solids need to know about one wall.
struct WallInfo {
    const Wall* wall = nullptr;
    double height = 0.0;
    double half = 0.0;
    std::vector<Vec2> line; // the drawn centre line, plan coordinates
    std::vector<std::vector<Vec2>> bands; // the band outlines, world coordinates
    std::vector<Vec2> splits;             // where a merged face is cut again, world coordinates
    std::vector<Vec2> passed;             // T junction end corners that must not stay on a merged face
};

// Turns a world point into a plan point and back; the two are the same flip.
Vec2 flipped(Vec2 p)
{
    return {p.x, -p.y};
}

// A list of points as a Clipper path.
Clipper2Lib::PathD toPath(const std::vector<Vec2>& points)
{
    Clipper2Lib::PathD path;
    path.reserve(points.size());
    for (const Vec2& p : points) path.emplace_back(p.x, p.y);
    return path;
}

// A Clipper path as a list of points.
std::vector<Vec2> fromPath(const Clipper2Lib::PathD& path)
{
    std::vector<Vec2> points;
    points.reserve(path.size());
    for (const Clipper2Lib::PointD& p : path) points.push_back({p.x, p.y});
    return points;
}

using detail::withoutRepeats;

// The ring turned to run anticlockwise (or clockwise) as seen from above, by the world shoelace sum.
std::vector<Vec2> oriented(std::vector<Vec2> ring, bool anticlockwise)
{
    if ((signedArea(ring) > 0.0) != anticlockwise) std::reverse(ring.begin(), ring.end());
    return ring;
}

// The ring rotated to start at its lowest x, then lowest y, so equal shapes give equal lists.
std::vector<Vec2> startedAtLowest(std::vector<Vec2> ring)
{
    if (ring.empty()) return ring;
    std::size_t best = 0;
    for (std::size_t i = 1; i < ring.size(); ++i) {
        if (ring[i].x < ring[best].x || (ring[i].x == ring[best].x && ring[i].y < ring[best].y)) best = i;
    }
    std::rotate(ring.begin(), ring.begin() + static_cast<std::ptrdiff_t>(best), ring.end());
    return ring;
}

// Whether a position is inside the rings by the even odd rule.
bool insideRings(Vec2 position, const std::vector<std::vector<Vec2>>& rings)
{
    int count = 0;
    for (const std::vector<Vec2>& ring : rings) {
        if (ring.size() >= 3 && insidePolygon(position, ring)) ++count;
    }
    return count % 2 == 1;
}

// The ring with a point added wherever one of the given points lies on one of its edges, so an edge that
// the union merged across two walls is cut again where the walls' bands met.
std::vector<Vec2> splitAtVertices(const std::vector<Vec2>& ring, const std::vector<Vec2>& vertices)
{
    std::vector<Vec2> out;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2 a = ring[i];
        const Vec2 b = ring[(i + 1) % ring.size()];
        out.push_back(a);
        const double length = distance(a, b);
        std::vector<std::pair<double, Vec2>> found;
        for (const Vec2& v : vertices) {
            const SegmentProjection hit = projectOntoSegment(v, a, b);
            if (hit.distance < kClose && hit.offset > kClose && hit.offset < length - kClose) found.emplace_back(hit.offset, v);
        }
        std::sort(found.begin(), found.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
        double last = 0.0;
        for (const auto& [offset, v] : found) {
            if (offset - last < kClose) continue;
            out.push_back(v);
            last = offset;
        }
    }
    return out;
}

// The ring without the straight-through points that lie on one of the given points, so a corner the union
// left on a merged face does not cut it.
std::vector<Vec2> withoutStraightAt(std::vector<Vec2> ring, const std::vector<Vec2>& points)
{
    if (points.empty()) return ring;
    for (std::size_t i = 0; i < ring.size() && ring.size() > 3;) {
        const std::size_t n = ring.size();
        const Vec2 a = ring[(i + n - 1) % n];
        const Vec2 b = ring[i];
        const Vec2 c = ring[(i + 1) % n];
        const bool onPoint = std::any_of(points.begin(), points.end(), [&](const Vec2& q) { return distance(q, b) < kClose; });
        const bool straight = std::fabs((b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x)) < kClose * 1e-3 + 1e-12 &&
                              (b.x - a.x) * (c.x - b.x) + (b.y - a.y) * (c.y - b.y) > 0.0;
        if (onPoint && straight) {
            ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
    return ring;
}

// The points where the faces of a wall's solid are cut again after the union: its band corners, except the
// corners of an end that runs past a T junction's point, which lie on the other walls' faces and would cut them
// away from the junction. Each through wall of a T junction adds the points where its faces cross the junction,
// the one place the faces of the two walls change.
std::vector<Vec2> splitPoints(const Floor& floor, const Wall& wall, const std::vector<std::vector<Vec2>>& bands,
                              std::vector<Vec2>& passed)
{
    std::vector<detail::TEnd> ends;
    for (const bool atStart : {true, false}) {
        const detail::TEnd t = detail::tJunctionEnd(floor, wall, atStart);
        if (t.found) ends.push_back(t);
    }
    std::vector<Vec2> out;
    for (const std::vector<Vec2>& band : bands) {
        for (const Vec2& v : band) {
            const Vec2 p = flipped(v);
            const bool past = std::any_of(ends.begin(), ends.end(), [&](const detail::TEnd& t) {
                return detail::dot({p.x - t.point.x, p.y - t.point.y}, t.outward) > kClose;
            });
            if (!past) {
                out.push_back(v);
            } else {
                passed.push_back(v);
            }
        }
    }
    const std::size_t kept = out.size();
    for (const detail::TEnd& t : ends) {
        if (t.stem) continue;
        for (const double side : {wall.thickness / 2.0, -wall.thickness / 2.0}) {
            const Vec2 v = flipped(detail::plus(t.point, t.face, side));
            const bool have = std::any_of(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(kept),
                                          [&](const Vec2& o) { return distance(o, v) < kClose; });
            if (!have) out.push_back(v);
        }
    }
    return out;
}

// What one edge of a ring shows. a and b are world points.
WallEdge tagEdge(Vec2 a, Vec2 b, const std::vector<const WallInfo*>& group, const std::vector<RoomArea>& rooms)
{
    const Vec2 pa = flipped(a);
    const Vec2 pb = flipped(b);
    const Vec2 mid{(pa.x + pb.x) / 2.0, (pa.y + pb.y) / 2.0};
    const Vec2 along = detail::unit({pb.x - pa.x, pb.y - pa.y});

    WallEdge edge;
    double bestFace = 1e300;
    double bestNear = 1e300;
    const WallInfo* nearest = nullptr;
    for (const WallInfo* info : group) {
        double dist = 1e300;
        Vec2 direction{1.0, 0.0};
        Vec2 foot = info->line.empty() ? mid : info->line.front();
        for (std::size_t i = 0; i + 1 < info->line.size(); ++i) {
            const SegmentProjection hit = projectOntoSegment(mid, info->line[i], info->line[i + 1]);
            if (hit.distance < dist) {
                dist = hit.distance;
                direction = detail::unit({info->line[i + 1].x - info->line[i].x, info->line[i + 1].y - info->line[i].y});
                foot = hit.position;
            }
        }
        if (dist < bestNear - kTie) {
            bestNear = dist;
            nearest = info;
        }
        const double diff = std::fabs(dist - info->half);
        const double cross = along.x * direction.y - along.y * direction.x;
        if (diff <= kFaceTolerance && std::fabs(cross) <= std::sin(kInLineAngle) && diff < bestFace - kTie) {
            bestFace = diff;
            edge.wall = info->wall->id;
            const Vec2 offset{mid.x - foot.x, mid.y - foot.y};
            edge.side = detail::dot(offset, rightOf(direction)) >= 0.0 ? WallSide::Right : WallSide::Left;
        }
    }
    if (edge.wall.empty() && nearest) {
        edge.wall = nearest->wall->id;
        edge.side.reset();
    }

    const Vec2 dw = detail::unit({b.x - a.x, b.y - a.y});
    const Vec2 probeWorld{(a.x + b.x) / 2.0 + dw.y * kBuildFaceProbe, (a.y + b.y) / 2.0 - dw.x * kBuildFaceProbe};
    const Vec2 probe = flipped(probeWorld);
    for (const RoomArea& room : rooms) {
        if (insideRings(probe, room.rings)) {
            edge.room = room.id;
            break;
        }
    }
    return edge;
}

// Makes a tagged ring from finished points: in the right direction, with every split point in place.
WallRing makeRing(const std::vector<Vec2>& points, const std::vector<const WallInfo*>& group,
                  const std::vector<RoomArea>& rooms)
{
    WallRing ring;
    ring.points = points;
    for (std::size_t i = 0; i < ring.points.size(); ++i) {
        ring.edges.push_back(tagEdge(ring.points[i], ring.points[(i + 1) % ring.points.size()], group, rooms));
    }
    return ring;
}

// The smallest wall id among the edges of a solid, empty when it has none.
Id smallestWall(const WallSolid& solid)
{
    Id best;
    const auto look = [&](const WallRing& ring) {
        for (const WallEdge& e : ring.edges) {
            if (!e.wall.empty() && (best.empty() || e.wall < best)) best = e.wall;
        }
    };
    look(solid.outline);
    for (const WallRing& h : solid.holes) look(h);
    return best;
}

// Whether most of a ring's points are inside another ring.
bool mostlyInside(const std::vector<Vec2>& inner, const std::vector<Vec2>& outer)
{
    std::size_t in = 0;
    for (const Vec2& p : inner) {
        if (insidePolygon(p, outer)) ++in;
    }
    return in * 2 >= inner.size();
}

// A ring from a Clipper result with its area.
struct AreaRing {
    std::vector<Vec2> points;
    double area = 0.0;
};

// A wall solid before its edges are tagged: the walls of its height and its rings in world X and Y.
struct SolidRings {
    double height = 0.0;
    const std::vector<const WallInfo*>* group = nullptr;
    std::vector<Vec2> outline;
    std::vector<std::vector<Vec2>> holes;
};

// Every point of the rings of a solid.
std::vector<Vec2> pointsOf(const SolidRings& solid)
{
    std::vector<Vec2> points = solid.outline;
    for (const std::vector<Vec2>& hole : solid.holes) points.insert(points.end(), hole.begin(), hole.end());
    return points;
}

// Moves each point of the ring onto the nearest given point closer than kClose, and says whether any moved.
// Rounding in the cut of a lower solid leaves its corners a hair beside the taller solid's.
bool snapRing(std::vector<Vec2>& ring, const std::vector<Vec2>& targets)
{
    bool moved = false;
    for (Vec2& p : ring) {
        double best = kClose;
        const Vec2* nearest = nullptr;
        for (const Vec2& q : targets) {
            const double d = distance(p, q);
            if (d < best) {
                best = d;
                nearest = &q;
            }
        }
        if (nearest && !(*nearest == p)) {
            p = *nearest;
            moved = true;
        }
    }
    return moved;
}

// Makes touching solids of different heights meet corner to corner, so no corner of one sits in the middle of
// an edge of another (that breaks the Boolean cuts of the openings). Lower corners a hair beside a taller
// corner become it, then every edge gets a point where a corner of another height lies on it. Solids come
// tallest first; solids of one height are not changed.
void conformTouchingSolids(std::vector<SolidRings>& solids)
{
    for (std::size_t i = 0; i < solids.size(); ++i) {
        std::vector<Vec2> taller;
        for (std::size_t j = 0; j < i; ++j) {
            if (solids[j].height <= solids[i].height) continue;
            const std::vector<Vec2> points = pointsOf(solids[j]);
            taller.insert(taller.end(), points.begin(), points.end());
        }
        if (taller.empty()) continue;
        const auto settle = [&](std::vector<Vec2>& ring) {
            if (snapRing(ring, taller)) ring = detail::cleanedWallRing(withoutRepeats(ring));
        };
        settle(solids[i].outline);
        for (std::vector<Vec2>& hole : solids[i].holes) settle(hole);
    }

    std::vector<std::vector<Vec2>> corners;
    for (const SolidRings& solid : solids) corners.push_back(pointsOf(solid));
    for (std::size_t i = 0; i < solids.size(); ++i) {
        std::vector<Vec2> others;
        for (std::size_t j = 0; j < solids.size(); ++j) {
            if (solids[j].height == solids[i].height) continue;
            others.insert(others.end(), corners[j].begin(), corners[j].end());
        }
        if (others.empty()) continue;
        solids[i].outline = splitAtVertices(solids[i].outline, others);
        for (std::vector<Vec2>& hole : solids[i].holes) hole = splitAtVertices(hole, others);
    }
}

// Rotates a ring to start at the lowest point and runs it in the wanted direction.
std::vector<Vec2> canonical(const std::vector<Vec2>& ring, bool anticlockwise)
{
    return startedAtLowest(oriented(ring, anticlockwise));
}

// The outline of a polygon pushed in by a distance, the largest piece, anticlockwise. Empty when nothing is
// left.
std::vector<Vec2> pushedIn(const std::vector<Vec2>& outline, double delta)
{
    const Clipper2Lib::PathsD result = Clipper2Lib::InflatePaths(Clipper2Lib::PathsD{toPath(outline)}, -delta,
                                                                 Clipper2Lib::JoinType::Miter,
                                                                 Clipper2Lib::EndType::Polygon, 10.0, kPrecision);
    std::vector<Vec2> best;
    double bestArea = 0.0;
    for (const Clipper2Lib::PathD& path : result) {
        std::vector<Vec2> points = withoutRepeats(fromPath(path));
        if (points.size() < 3) continue;
        const double area = std::fabs(signedArea(points));
        if (area > bestArea) {
            bestArea = area;
            best = std::move(points);
        }
    }
    if (bestArea < 1e-9) return {};
    return oriented(std::move(best), true);
}

// Whether the outline has a straight bottom edge along the whole width of its box.
bool hasFlatBottom(const std::vector<Vec2>& outline, double width)
{
    bool left = false;
    bool right = false;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Vec2 a = outline[i];
        const Vec2 b = outline[(i + 1) % outline.size()];
        if (std::fabs(a.y) > 1e-9 || std::fabs(b.y) > 1e-9) continue;
        left = left || std::min(a.x, b.x) <= -width / 2.0 + 1e-9;
        right = right || std::max(a.x, b.x) >= width / 2.0 - 1e-9;
    }
    return left && right;
}

// The outline made smaller by the frame width on every side. When keepBottom is set the bottom stays put:
// the shape is first carried down below the floor, pushed in, and cut off at v = 0.
std::vector<Vec2> frameOutline(const std::vector<Vec2>& outline, double width, bool keepBottom)
{
    if (!keepBottom) return pushedIn(outline, kOpeningFrameWidth);
    const double reach = 1.0;
    const Clipper2Lib::PathsD below{
        toPath({{-width / 2.0, -reach}, {width / 2.0, -reach}, {width / 2.0, 0.0}, {-width / 2.0, 0.0}})};
    const Clipper2Lib::PathsD joined =
        Clipper2Lib::Union(Clipper2Lib::PathsD{toPath(outline)}, below, Clipper2Lib::FillRule::NonZero, kPrecision);
    std::vector<Vec2> best;
    double bestArea = 0.0;
    for (const Clipper2Lib::PathD& path : joined) {
        std::vector<Vec2> points = withoutRepeats(fromPath(path));
        if (points.size() < 3) continue;
        const double area = std::fabs(signedArea(points));
        if (area > bestArea) {
            bestArea = area;
            best = std::move(points);
        }
    }
    if (best.empty()) return {};
    const std::vector<Vec2> pushed = pushedIn(best, kOpeningFrameWidth);
    if (pushed.empty()) return {};
    double top = 0.0;
    for (const Vec2& p : outline) top = std::max(top, p.y);
    const Clipper2Lib::PathsD cut = Clipper2Lib::Intersect(
        Clipper2Lib::PathsD{toPath(pushed)},
        Clipper2Lib::PathsD{toPath({{-width, 0.0}, {width, 0.0}, {width, top + 1.0}, {-width, top + 1.0}})},
        Clipper2Lib::FillRule::NonZero, kPrecision);
    std::vector<Vec2> result;
    double resultArea = 0.0;
    for (const Clipper2Lib::PathD& path : cut) {
        std::vector<Vec2> points = withoutRepeats(fromPath(path));
        if (points.size() < 3) continue;
        const double area = std::fabs(signedArea(points));
        if (area > resultArea) {
            resultArea = area;
            result = std::move(points);
        }
    }
    if (resultArea < 1e-9) return {};
    return oriented(std::move(result), true);
}

// The outline with extra points on every edge that runs along u, at the given u values, so a cut on a curved
// wall can follow the curve.
std::vector<Vec2> withBreaks(const std::vector<Vec2>& outline, const std::vector<double>& breaks)
{
    std::vector<Vec2> out;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Vec2 a = outline[i];
        const Vec2 b = outline[(i + 1) % outline.size()];
        out.push_back(a);
        const double lo = std::min(a.x, b.x);
        const double hi = std::max(a.x, b.x);
        if (hi - lo < 1e-9) continue;
        std::vector<double> inside;
        for (const double u : breaks) {
            if (u > lo + 1e-9 && u < hi - 1e-9) inside.push_back(u);
        }
        if (a.x > b.x) std::reverse(inside.begin(), inside.end());
        for (const double u : inside) {
            const double k = (u - a.x) / (b.x - a.x);
            out.push_back({u, a.y + (b.y - a.y) * k});
        }
    }
    return out;
}

}

// A plan position in world X and Y.
Vec2 planToWorld(Vec2 plan)
{
    return {plan.x, -plan.y};
}

// Mirrors y back to the plan's.
Vec2 worldToPlan(Vec2 world)
{
    return {world.x, -world.y};
}

// The level of each floor, measured from the ground floor's.
std::vector<double> floorElevations(const Plan& plan)
{
    std::vector<double> levels;
    double level = 0.0;
    for (const Floor& floor : plan.floors) {
        levels.push_back(level);
        level += floorRise(floor);
    }
    if (levels.empty()) return levels;
    const std::optional<std::size_t> ground = floorIndex(plan, groundLevelFloor(plan).id);
    const double base = ground ? levels[*ground] : 0.0;
    for (double& l : levels) l -= base;
    return levels;
}

// The walls of a floor as solids that never overlap.
std::vector<WallSolid> wallSolids(const Floor& floor)
{
    std::vector<const Wall*> ordered;
    for (const Wall& w : floor.walls) {
        if (isSolidWall(w)) ordered.push_back(&w);
    }
    std::sort(ordered.begin(), ordered.end(), [](const Wall* a, const Wall* b) { return a->id < b->id; });

    std::vector<WallInfo> infos;
    for (const Wall* wall : ordered) {
        WallInfo info;
        info.wall = wall;
        info.height = wallHeight(floor, *wall);
        info.half = wall->thickness / 2.0;
        info.line = wallPath(floor, *wall).centreLine;
        for (const std::vector<Vec2>& band : detail::wallBandWith(floor, *wall, true)) {
            std::vector<Vec2> world;
            for (const Vec2& p : band) world.push_back(flipped(p));
            info.bands.push_back(std::move(world));
        }
        if (info.bands.empty() || info.line.size() < 2) continue;
        info.splits = splitPoints(floor, *wall, info.bands, info.passed);
        infos.push_back(std::move(info));
    }
    if (infos.empty()) return {};

    std::vector<RoomArea> rooms;
    for (const Room& room : floor.rooms) {
        const RoomShape shape = roomShape(floor, room);
        if (shape.closed) rooms.push_back({room.id, shape.floorArea});
    }

    std::map<double, std::vector<const WallInfo*>, std::greater<double>> byHeight;
    for (const WallInfo& info : infos) byHeight[info.height].push_back(&info);

    std::vector<SolidRings> pieces;
    for (const auto& [height, group] : byHeight) {
        Clipper2Lib::PathsD subject;
        std::vector<Vec2> vertices;
        std::vector<Vec2> passed;
        for (const WallInfo* info : group) {
            for (const std::vector<Vec2>& band : info->bands) {
                subject.push_back(toPath(band));
            }
            vertices.insert(vertices.end(), info->splits.begin(), info->splits.end());
            passed.insert(passed.end(), info->passed.begin(), info->passed.end());
        }
        Clipper2Lib::PathsD taller;
        for (const WallInfo& info : infos) {
            if (info.height <= height) continue;
            for (const std::vector<Vec2>& band : info.bands) taller.push_back(toPath(band));
        }
        const Clipper2Lib::PathsD shape =
            taller.empty() ? Clipper2Lib::Union(subject, Clipper2Lib::FillRule::NonZero, kPrecision)
                           : Clipper2Lib::Difference(subject, taller, Clipper2Lib::FillRule::NonZero, kPrecision);

        std::vector<AreaRing> outers;
        std::vector<AreaRing> holes;
        for (const Clipper2Lib::PathD& path : shape) {
            AreaRing ring;
            ring.points = detail::cleanedWallRing(fromPath(path));
            if (ring.points.size() < 3) continue;
            ring.area = signedArea(ring.points);
            if (std::fabs(ring.area) < 1e-9) continue;
            (ring.area > 0.0 ? outers : holes).push_back(std::move(ring));
        }

        std::vector<std::vector<AreaRing>> holesOf(outers.size());
        for (AreaRing& hole : holes) {
            std::size_t owner = outers.size();
            for (std::size_t i = 0; i < outers.size(); ++i) {
                if (!mostlyInside(hole.points, outers[i].points)) continue;
                if (owner == outers.size() || outers[i].area < outers[owner].area) owner = i;
            }
            if (owner < outers.size()) holesOf[owner].push_back(std::move(hole));
        }

        for (std::size_t i = 0; i < outers.size(); ++i) {
            SolidRings piece;
            piece.height = height;
            piece.group = &group;
            piece.outline = splitAtVertices(withoutStraightAt(canonical(outers[i].points, true), passed), vertices);
            std::vector<std::vector<Vec2>> rings;
            for (const AreaRing& h : holesOf[i]) rings.push_back(canonical(h.points, false));
            std::sort(rings.begin(), rings.end(), [](const auto& a, const auto& b) {
                return a.front().x != b.front().x ? a.front().x < b.front().x : a.front().y < b.front().y;
            });
            for (const std::vector<Vec2>& ring : rings) piece.holes.push_back(splitAtVertices(withoutStraightAt(ring, passed), vertices));
            pieces.push_back(std::move(piece));
        }
    }

    conformTouchingSolids(pieces);

    const double bottom = lowestLevel(floor);
    std::vector<WallSolid> solids;
    for (const SolidRings& piece : pieces) {
        if (piece.outline.size() < 3) continue;
        WallSolid solid;
        solid.height = piece.height;
        solid.bottom = bottom;
        solid.outline = makeRing(piece.outline, *piece.group, rooms);
        for (const std::vector<Vec2>& ring : piece.holes) {
            if (ring.size() >= 3) solid.holes.push_back(makeRing(ring, *piece.group, rooms));
        }
        solids.push_back(std::move(solid));
    }

    std::stable_sort(solids.begin(), solids.end(), [](const WallSolid& a, const WallSolid& b) {
        if (a.height != b.height) return a.height > b.height;
        const Id x = smallestWall(a);
        const Id y = smallestWall(b);
        if (x != y) return x < y;
        const Vec2 p = a.outline.points.front();
        const Vec2 q = b.outline.points.front();
        return p.x != q.x ? p.x < q.x : p.y < q.y;
    });
    applyWallSlopes(floor, solids);
    return solids;
}

namespace {

// The wall band an opening of corner glass clears, from reach past its corner point up to its jamb, on the plan.
std::vector<Vec2> cornerStrip(const Floor& floor, const Opening& opening, HingeEnd end, double reach)
{
    const Wall* wall = findWall(floor, opening.wall);
    if (!wall) return {};
    const WallCurve curve = wallCurve(floor, *wall);
    const bool atStart = end == HingeEnd::Start;
    const Vec2 corner = pointAlong(curve, atStart ? 0.0 : curve.length);
    Vec2 into = tangentAlong(curve, 0.0);
    if (!atStart) into = {-into.x, -into.y};
    const Vec2 side = rightOf(into);
    const double jamb = atStart ? opening.offset - opening.width / 2.0 : curve.length - opening.offset - opening.width / 2.0;
    const double half = wall->thickness / 2.0 + kClose;
    const auto at = [&](double u, double w) {
        return Vec2{corner.x + into.x * u + side.x * w, corner.y + into.y * u + side.y * w};
    };
    return {at(-reach, -half), at(jamb, -half), at(jamb, half), at(-reach, half)};
}

// The part of a wall's own outline that lies along an opening, so the threshold of a doorway on a curved wall meets
// the room floor on the same polyline. A straight wall keeps the opening's footprint.
std::vector<Vec2> wallSpanArea(const Floor& floor, const Opening& opening, const OpeningPlacement& placement)
{
    const Wall* wall = findWall(floor, opening.wall);
    if (!wall || placement.centreLine.size() < 2 || !wallCurve(floor, *wall).curved) return placement.footprint;
    const detail::BandEnd first{placement.centreLine.front(), placement.startTangent};
    const detail::BandEnd last{placement.centreLine.back(), placement.endTangent};
    const std::vector<Vec2> strip = detail::bandAround(placement.centreLine, wall->thickness / 2.0 + 0.5, first, last);
    Clipper2Lib::PathsD outlines;
    for (const std::vector<Vec2>& outline : wallOutline(floor, *wall)) outlines.push_back(toPath(outline));
    std::vector<Vec2> best;
    double bestArea = 0.0;
    for (const Clipper2Lib::PathD& path :
         Clipper2Lib::Intersect(outlines, Clipper2Lib::PathsD{toPath(strip)}, Clipper2Lib::FillRule::NonZero, kPrecision)) {
        std::vector<Vec2> ring = withoutRepeats(fromPath(path));
        const double area = std::fabs(signedArea(ring));
        if (ring.size() >= 3 && area > bestArea) {
            best = std::move(ring);
            bestArea = area;
        }
    }
    return best.empty() ? placement.footprint : best;
}

// The floor of a doorway at floor level, on the plan: the opening's own footprint and, at each corner of corner
// glass where its id is the lower, the wall the two openings clear there, kept to the two walls' outlines.
std::vector<Vec2> thresholdArea(const Floor& floor, const Opening& opening, const OpeningPlacement& placement,
                                const std::optional<OpeningCorner>& start, const std::optional<OpeningCorner>& end)
{
    const std::vector<Vec2> span = wallSpanArea(floor, opening, placement);
    Clipper2Lib::PathsD pieces{toPath(span)};
    const auto addCorner = [&](const std::optional<OpeningCorner>& corner, HingeEnd side) {
        if (!corner || !(opening.id < corner->opening)) return;
        const Opening* partner = findOpening(floor, corner->opening);
        const Wall* own = findWall(floor, opening.wall);
        const Wall* other = partner ? findWall(floor, partner->wall) : nullptr;
        if (!own || !other) return;
        const HingeEnd partnerEnd = other->from == corner->point ? HingeEnd::Start : HingeEnd::End;
        const std::optional<OpeningCorner> back = openingCorner(floor, *partner, partnerEnd);
        if (!back) return;
        const Clipper2Lib::PathsD strips{toPath(cornerStrip(floor, opening, side, corner->reach)),
                                         toPath(cornerStrip(floor, *partner, partnerEnd, back->reach))};
        Clipper2Lib::PathsD walls;
        for (const std::vector<Vec2>& outline : wallOutline(floor, *own)) walls.push_back(toPath(outline));
        for (const std::vector<Vec2>& outline : wallOutline(floor, *other)) walls.push_back(toPath(outline));
        for (const Clipper2Lib::PathD& path :
             Clipper2Lib::Intersect(strips, walls, Clipper2Lib::FillRule::NonZero, kPrecision)) {
            pieces.push_back(path);
        }
    };
    addCorner(start, HingeEnd::Start);
    addCorner(end, HingeEnd::End);
    if (pieces.size() == 1) return span;
    std::vector<Vec2> best;
    double bestArea = 0.0;
    for (const Clipper2Lib::PathD& path : Clipper2Lib::Union(pieces, Clipper2Lib::FillRule::NonZero, kPrecision)) {
        std::vector<Vec2> ring = withoutRepeats(fromPath(path));
        const double area = std::fabs(signedArea(ring));
        if (ring.size() >= 3 && area > bestArea) {
            best = std::move(ring);
            bestArea = area;
        }
    }
    return best.empty() ? span : best;
}

}

// Works out how one opening is built on a floor at a level.
OpeningBuildResult openingBuild(const Floor& floor, const Opening& opening, double elevation)
{
    OpeningBuildResult result;
    OpeningBuild& out = result.opening;
    out.id = opening.id;
    out.wall = opening.wall;
    out.type = opening.type;
    out.shape = opening.shape;
    result.status = checkOpeningFit(floor, opening);
    if (!result.status.ok()) return result;

    const Wall* wall = findWall(floor, opening.wall);
    const OpeningShape* shape = findOpeningShape(opening.shape);
    const WallCurve curve = wallCurve(floor, *wall);
    const OpeningPlacement placement = openingPlacement(floor, opening);

    out.width = opening.width;
    out.height = opening.height;
    const double base = openingLevel(floor, opening).base();
    out.sill = opening.sill + base;
    out.hinge = opening.hinge;
    out.swing = opening.swing;
    out.frame = opening.frame;
    out.fill = openingFill(opening);
    if (out.fill == std::optional<std::string>("jali")) out.jali = opening.jali.value_or(JaliFill{});
    out.fit = opening.fit;
    out.depth = opening.depth.value_or(0.0);
    out.plynthFrame = plynthFrameOn(opening);
    out.cornerStart = openingCorner(floor, opening, HingeEnd::Start);
    out.cornerEnd = openingCorner(floor, opening, HingeEnd::End);
    out.thickness = thicknessAt(floor, *wall, base + opening.sill + opening.height / 2.0);
    out.shear = leanShiftAt(*wall, 1.0);
    out.curved = curve.curved;
    if (curve.curved) out.curve = OpeningCurve{planToWorld(curve.centre), curve.radius};

    const Vec2 tangentPlan = tangentAlong(curve, opening.offset);
    const Vec2 rightPlan = rightOf(tangentPlan);
    out.centre = planToWorld(placement.centre);
    out.tangent = planToWorld(tangentPlan);
    out.right = planToWorld(rightPlan);

    out.outline = shape->outline(opening.width, opening.height);
    const bool flatBottom = hasFlatBottom(out.outline, opening.width);
    const bool keepBottom = opening.sill <= 1e-9 && opening.type != OpeningType::Window && flatBottom;
    out.innerOutline = frameOutline(out.outline, opening.width, keepBottom);

    std::vector<double> breaks;
    if (curve.curved) {
        const int count = arcSegmentCount(curve.radius, std::fabs(curve.sweep) * opening.width / curve.length);
        for (int k = 1; k < count; ++k) breaks.push_back(-opening.width / 2.0 + opening.width * k / count);
    }
    std::vector<Vec2> cutOutline = curve.curved ? withBreaks(out.outline, breaks) : out.outline;
    // Corner glass cuts on past the corner point, so the wall's corner goes (only on straight walls).
    for (Vec2& uv : cutOutline) {
        if (out.cornerStart && uv.x <= -opening.width / 2.0 + 1e-9) uv.x = out.cornerStart->u - out.cornerStart->reach;
        if (out.cornerEnd && uv.x >= opening.width / 2.0 - 1e-9) uv.x = out.cornerEnd->u + out.cornerEnd->reach;
    }

    const double wallTop = wallHeight(floor, *wall);
    const bool touchesTop = base + opening.sill + opening.height >= wallTop - 1e-9;
    const bool touchesFloor = opening.sill <= 1e-9;
    const double reach = wall->thickness / 2.0 + kBuildCutMargin;
    for (const Vec2& uv : cutOutline) {
        Vec2 centre = placement.centre;
        Vec2 tangent = tangentPlan;
        if (curve.curved) {
            const double at = std::clamp(opening.offset + uv.x, 0.0, curve.length);
            centre = pointAlong(curve, at);
            tangent = tangentAlong(curve, at);
        } else {
            centre = detail::plus(centre, tangentPlan, uv.x);
        }
        const Vec2 normal = rightOf(tangent);
        double z = elevation + out.sill + uv.y;
        if (touchesFloor && uv.y <= 1e-9) z -= kBuildCutMargin;
        if (touchesTop && uv.y >= opening.height - 1e-9) z += kBuildCutMargin;
        if (base != 0.0) z = std::min(z, elevation + wallTop + kBuildCutMargin);
        double reachHere = reach;
        if (out.shear != 0.0 || wall->batter != 0.0) {
            const double up = z - elevation;
            centre = detail::plus(centre, normal, leanShiftAt(*wall, up));
            reachHere = std::max(reach, thicknessAt(floor, *wall, up) / 2.0 + kBuildCutMargin);
        }
        const Vec2 r = planToWorld(detail::plus(centre, normal, reachHere));
        const Vec2 l = planToWorld(detail::plus(centre, normal, -reachHere));
        out.cutter.right.push_back({r.x, r.y, z});
        out.cutter.left.push_back({l.x, l.y, z});
    }

    if (opening.sill <= 1e-9) {
        std::vector<Vec2> ring;
        for (const Vec2& p : thresholdArea(floor, opening, placement, out.cornerStart, out.cornerEnd)) {
            ring.push_back(planToWorld(p));
        }
        out.threshold = oriented(withoutRepeats(ring), true);
    }
    return result;
}

// Works out a room's floor and ceiling.
std::optional<RoomBuild> roomBuild(const Floor& floor, const Room& room, double elevation)
{
    const RoomShape shape = roomShape(floor, room);
    if (!shape.closed) return std::nullopt;

    RoomBuild out;
    out.id = room.id;
    out.type = room.type;
    out.area = shape.area;
    const RoomLevel level = roomLevel(floor, room);
    out.floorZ = elevation + level.floor;
    out.ceilingZ = elevation + level.ceiling;

    std::vector<AreaRing> outers;
    std::vector<AreaRing> holes;
    for (const std::vector<Vec2>& ring : shape.floorArea) {
        AreaRing r;
        for (const Vec2& p : ring) r.points.push_back(flipped(p));
        r.points = withoutRepeats(r.points);
        if (r.points.size() < 3) continue;
        r.area = signedArea(ring);
        (r.area > 0.0 ? outers : holes).push_back(std::move(r));
    }
    std::vector<WorldPolygon> polygons(outers.size());
    std::vector<double> areas;
    for (std::size_t i = 0; i < outers.size(); ++i) {
        polygons[i].outline = canonical(outers[i].points, true);
        areas.push_back(outers[i].area);
    }
    for (const AreaRing& hole : holes) {
        std::size_t owner = outers.size();
        for (std::size_t i = 0; i < outers.size(); ++i) {
            if (!mostlyInside(hole.points, outers[i].points)) continue;
            if (owner == outers.size() || areas[i] < areas[owner]) owner = i;
        }
        if (owner < outers.size()) polygons[owner].holes.push_back(canonical(hole.points, false));
    }
    out.polygons = std::move(polygons);
    out.ceilingPolygons = out.polygons;
    return out;
}

namespace {

// The polygons of a clip result: outer rings with the holes that lie inside them, in a fixed order.
std::vector<WorldPolygon> polygonsOfPaths(const Clipper2Lib::PathsD& result)
{
    std::vector<AreaRing> outers;
    std::vector<AreaRing> holes;
    for (const Clipper2Lib::PathD& path : result) {
        AreaRing r;
        r.points = withoutRepeats(fromPath(path));
        if (r.points.size() < 3) continue;
        r.area = signedArea(r.points);
        (r.area > 0.0 ? outers : holes).push_back(std::move(r));
    }
    std::vector<WorldPolygon> out(outers.size());
    for (std::size_t i = 0; i < outers.size(); ++i) out[i].outline = canonical(outers[i].points, true);
    for (const AreaRing& hole : holes) {
        std::size_t owner = outers.size();
        for (std::size_t i = 0; i < outers.size(); ++i) {
            if (!mostlyInside(hole.points, outers[i].points)) continue;
            if (owner == outers.size() || outers[i].area < outers[owner].area) owner = i;
        }
        if (owner < outers.size()) out[owner].holes.push_back(canonical(hole.points, false));
    }
    std::sort(out.begin(), out.end(), [](const WorldPolygon& a, const WorldPolygon& b) {
        return a.outline.front().x != b.outline.front().x ? a.outline.front().x < b.outline.front().x
                                                          : a.outline.front().y < b.outline.front().y;
    });
    return out;
}

// The rings of polygons as clip paths.
Clipper2Lib::PathsD pathsOfPolygons(const std::vector<WorldPolygon>& polygons)
{
    Clipper2Lib::PathsD paths;
    for (const WorldPolygon& p : polygons) {
        paths.push_back(toPath(p.outline));
        for (const std::vector<Vec2>& h : p.holes) paths.push_back(toPath(h));
    }
    return paths;
}

}

// The polygons with the holes cut out of them. Holes inside a polygon become its holes again.
std::vector<WorldPolygon> withoutHoles(const std::vector<WorldPolygon>& polygons, const std::vector<WorldPolygon>& cuts)
{
    if (cuts.empty()) return polygons;
    const Clipper2Lib::PathsD subject = pathsOfPolygons(polygons);
    Clipper2Lib::PathsD clip;
    for (const WorldPolygon& c : cuts) clip.push_back(toPath(c.outline));
    // Overlapping cuts are joined first, so where two footprints overlap the material stays removed.
    const Clipper2Lib::PathsD cutUnion = Clipper2Lib::Union(clip, Clipper2Lib::FillRule::NonZero, kPrecision);
    return polygonsOfPaths(Clipper2Lib::Difference(subject, cutUnion, Clipper2Lib::FillRule::EvenOdd, kPrecision));
}

namespace {

// Whether an opening shape's top edge runs the whole width, so a head face can close it at the wall top.
bool hasFlatTop(const std::vector<Vec2>& outline, double width)
{
    double top = -1e300;
    for (const Vec2& p : outline) top = std::max(top, p.y);
    double low = 1e300;
    double high = -1e300;
    for (const Vec2& p : outline) {
        if (p.y < top - 1e-9) continue;
        low = std::min(low, p.x);
        high = std::max(high, p.x);
    }
    return high - low >= width - 1e-9;
}

// The head faces of the openings of a room's walls that reach the wall top, on the plan in world coordinates. The
// wall is cut through at the top there, so the ceiling carries on across the opening: the whole width of the wall
// where no other room is on its far side, else the half on this room's side.
Clipper2Lib::PathsD openingHeads(const Floor& floor, const Room& room, const RoomShape& shape)
{
    Clipper2Lib::PathsD heads;
    Clipper2Lib::PathsD rings;
    const double ceiling = roomLevel(floor, room).ceiling;
    for (const Opening& opening : floor.openings) {
        const Wall* wall = findWall(floor, opening.wall);
        if (!wall || !isSolidWall(*wall)) continue;
        if (std::find(room.walls.begin(), room.walls.end(), wall->id) == room.walls.end()) continue;
        const double wallTop = wallHeight(floor, *wall);
        if (std::fabs(ceiling - wallTop) > 1e-6) continue;
        if (openingLevel(floor, opening).base() + opening.sill + opening.height < wallTop - 1e-9) continue;
        const OpeningShape* openingShape = findOpeningShape(opening.shape);
        if (!openingShape || !hasFlatTop(openingShape->outline(opening.width, opening.height), opening.width)) continue;
        const OpeningPlacement placement = openingPlacement(floor, opening);
        if (!placement.valid || placement.footprint.size() < 3) continue;

        const WallCurve curve = wallCurve(floor, *wall);
        const Vec2 normal = rightOf(tangentAlong(curve, opening.offset));
        const double reach = wall->thickness / 2.0 + 0.05;
        const Vec2 right{placement.centre.x + normal.x * reach, placement.centre.y + normal.y * reach};
        const Vec2 left{placement.centre.x - normal.x * reach, placement.centre.y - normal.y * reach};
        const Id onRight = roomAt(floor, right);
        const Id onLeft = roomAt(floor, left);
        if (onRight != room.id && onLeft != room.id) continue;
        std::vector<Vec2> footprint;
        for (const Vec2& p : placement.footprint) footprint.push_back(planToWorld(p));
        const Clipper2Lib::PathsD own{toPath(oriented(withoutRepeats(footprint), true))};
        if (onRight.empty() || onLeft.empty() || onRight == onLeft) {
            heads.push_back(own.front());
            continue;
        }
        if (rings.empty()) {
            for (std::size_t i = 0; i < shape.rings.size(); ++i) {
                std::vector<Vec2> world;
                for (const Vec2& p : shape.rings[i]) world.push_back(planToWorld(p));
                rings.push_back(toPath(oriented(withoutRepeats(world), i == 0)));
            }
        }
        for (const Clipper2Lib::PathD& path : Clipper2Lib::Intersect(own, rings, Clipper2Lib::FillRule::NonZero, kPrecision)) {
            heads.push_back(path);
        }
    }
    return heads;
}

}

// Works out a room's floor and ceiling with stair holes cut out of them.
std::optional<RoomBuild> roomBuild(const Floor& floor, const Room& room, double elevation,
                                   const std::vector<WorldPolygon>& floorHoles,
                                   const std::vector<WorldPolygon>& ceilingHoles)
{
    std::optional<RoomBuild> out = roomBuild(floor, room, elevation);
    if (!out) return out;
    const std::vector<WorldPolygon> whole = out->polygons;
    out->polygons = withoutHoles(whole, floorHoles);
    out->ceilingPolygons = withoutHoles(whole, ceilingHoles);
    Clipper2Lib::PathsD heads = openingHeads(floor, room, roomShape(floor, room));
    if (!heads.empty()) {
        // Heads over a stair well stay open like the rest of the ceiling.
        Clipper2Lib::PathsD all = pathsOfPolygons(out->ceilingPolygons);
        all.insert(all.end(), heads.begin(), heads.end());
        std::vector<WorldPolygon> joined = polygonsOfPaths(Clipper2Lib::Union(all, Clipper2Lib::FillRule::NonZero, kPrecision));
        out->ceilingPolygons = withoutHoles(joined, ceilingHoles);
    }
    return out;
}

namespace {

// A sloped step's outline in world X and Y with its top heights, both kept in step: repeated points dropped,
// then both turned round together to run anticlockwise.
void slopedRing(const StairStep& step, double elevation, StairStepBuild& built)
{
    std::vector<Vec2> points;
    std::vector<double> heights;
    for (std::size_t i = 0; i < step.outline.size(); ++i) {
        const Vec2 p = planToWorld(step.outline[i]);
        if (!points.empty() && distance(points.back(), p) < kClose) continue;
        points.push_back(p);
        heights.push_back(elevation + step.slopedTop[i]);
    }
    while (points.size() > 1 && distance(points.back(), points.front()) < kClose) {
        points.pop_back();
        heights.pop_back();
    }
    if (signedArea(points) < 0.0) {
        std::reverse(points.begin(), points.end());
        std::reverse(heights.begin(), heights.end());
    }
    built.outline = std::move(points);
    built.slopedTop = std::move(heights);
}

}

// Turns a stair layout into world coordinates at a floor level.
StairBuild stairBuild(const StairLayout& layout, double floorLevel)
{
    const double elevation = floorLevel + layout.startLevel;
    const auto ring = [](const std::vector<Vec2>& plan) {
        std::vector<Vec2> world;
        for (const Vec2& p : plan) world.push_back(planToWorld(p));
        return oriented(withoutRepeats(world), true);
    };
    StairBuild out;
    out.id = layout.stair;
    out.toFloor = layout.toFloor;
    out.rise = layout.rise;
    out.riserCount = layout.riserCount;
    out.riser = layout.riser;
    for (const StairStep& step : layout.steps) {
        StairStepBuild built;
        built.part = step.part;
        built.bottom = elevation + step.bottom;
        built.top = elevation + step.top;
        if (step.slopedTop.size() == step.outline.size() && !step.slopedTop.empty()) {
            slopedRing(step, elevation, built);
        } else {
            built.outline = ring(step.outline);
        }
        out.steps.push_back(std::move(built));
    }
    out.hole.outline = canonical(ring(layout.footprint), true);
    return out;
}

// The name of a roof part in the job.
std::string_view roofPartName(RoofPart part)
{
    switch (part) {
    case RoofPart::Covering: return "covering";
    case RoofPart::Underside: return "underside";
    case RoofPart::Edge: return "edge";
    case RoofPart::Gable: return "gable";
    case RoofPart::Parapet: return "parapet";
    case RoofPart::Glazing: return "glazing";
    }
    return "covering";
}

// The roof part for a name.
std::optional<RoofPart> roofPartFromName(std::string_view name)
{
    for (const RoofPart part : {RoofPart::Covering, RoofPart::Underside, RoofPart::Edge, RoofPart::Gable, RoofPart::Parapet, RoofPart::Glazing}) {
        if (roofPartName(part) == name) return part;
    }
    return std::nullopt;
}

// Where an item's asset goes in the world.
ItemPlacement itemPlacement(const Item& item, double elevation)
{
    ItemPlacement placement;
    placement.location = {item.x, -item.y, elevation + item.z};
    placement.rotationZ = item.rotation == 0.0 ? 0.0 : -item.rotation * std::numbers::pi / 180.0;
    if (item.tiltX != 0.0 || item.tiltY != 0.0) {
        const double rx = item.tiltX * std::numbers::pi / 180.0;
        const double ry = -item.tiltY * std::numbers::pi / 180.0;
        placement.rotationX = rx;
        placement.rotationY = ry;
        // The point the item turns about, above its bottom centre, and where the tilt carries it.
        const double h = item.onCeiling ? item.size.height : item.size.height / 2.0;
        const double carriedX = h * std::cos(rx) * std::sin(ry);
        const double carriedY = -h * std::sin(rx);
        const double carriedZ = h * std::cos(rx) * std::cos(ry);
        const double dx = -carriedX;
        const double dy = -carriedY;
        const double cz = std::cos(placement.rotationZ);
        const double sz = std::sin(placement.rotationZ);
        placement.location.x += dx * cz - dy * sz;
        placement.location.y += dx * sz + dy * cz;
        placement.location.z += h - carriedZ;
    }
    return placement;
}

}

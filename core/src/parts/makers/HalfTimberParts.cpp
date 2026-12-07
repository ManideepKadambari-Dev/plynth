#include "plynth/core/BuildParts.h"
#include "plynth/core/Columns.h"
#include "plynth/core/Facade.h"
#include "plynth/core/Geometry.h"
#include "plynth/core/HalfTimber.h"
#include "plynth/core/OpeningShapes.h"
#include "plynth/core/Openings.h"
#include "plynth/core/PartAssets.h"
#include "plynth/core/WallGeometry.h"

#include "PlanRingClean.h"
#include "parts/PartGeometry.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace plynth {

namespace {

namespace pg = partgeometry;

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    for (char& c : out) {
        if (c == '-') c = '_';
    }
    return out;
}

// a plus b times s.
Vec2 plus(Vec2 a, Vec2 b, double s)
{
    return {a.x + b.x * s, a.y + b.y * s};
}

// The dot product of two plan vectors.
double dot2(Vec2 a, Vec2 b)
{
    return a.x * b.x + a.y * b.y;
}

// a minus b in world space.
Vec3 minus3(const Vec3& a, const Vec3& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

// The dot product of two world vectors.
double dot3(const Vec3& a, const Vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// The normal of a ring by Newell's rule, not unit length.
Vec3 ringNormal(const std::vector<Vec3>& ring)
{
    Vec3 n;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec3& a = ring[i];
        const Vec3& b = ring[(i + 1) % ring.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

// Turns a ring round when it does not face the way wanted.
void faceWay(std::vector<Vec3>& ring, const Vec3& wanted)
{
    if (dot3(ringNormal(ring), wanted) < 0.0) std::reverse(ring.begin(), ring.end());
}

// A box in face coordinates (u along the wall, v up), anticlockwise.
Clipper2Lib::PathD faceBox(double u0, double v0, double u1, double v1)
{
    return {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
}

// A member of width w along the centre line from a to b, as an anticlockwise quad in face coordinates.
Clipper2Lib::PathD memberQuad(Vec2 a, Vec2 b, double w)
{
    const double length = std::hypot(b.x - a.x, b.y - a.y);
    if (length < 1e-9) return {};
    const Vec2 n{-(b.y - a.y) / length * w / 2.0, (b.x - a.x) / length * w / 2.0};
    return {{a.x - n.x, a.y - n.y}, {b.x - n.x, b.y - n.y}, {b.x + n.x, b.y + n.y}, {a.x + n.x, a.y + n.y}};
}

// Where a line along a straight wall, w across it from the centre line, runs inside a polygon: pairs of u values
// from where it goes in to where it comes out, by the even odd rule.
std::vector<std::pair<double, double>> lineInside(const std::vector<Vec2>& polygon, Vec2 origin, Vec2 along, Vec2 across,
                                                  double w)
{
    std::vector<double> crossings;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Vec2 p = polygon[i];
        const Vec2 q = polygon[(i + 1) % polygon.size()];
        const Vec2 dp{p.x - origin.x, p.y - origin.y};
        const Vec2 dq{q.x - origin.x, q.y - origin.y};
        const double sp = dot2(dp, across) - w;
        const double sq = dot2(dq, across) - w;
        if ((sp > 0.0) == (sq > 0.0)) continue;
        const double up = dot2(dp, along);
        const double uq = dot2(dq, along);
        crossings.push_back(up + (uq - up) * sp / (sp - sq));
    }
    std::sort(crossings.begin(), crossings.end());
    std::vector<std::pair<double, double>> out;
    for (std::size_t i = 0; i + 1 < crossings.size(); i += 2) out.emplace_back(crossings[i], crossings[i + 1]);
    return out;
}

// Whether a world point lies on the floor of a room of the floor.
bool inRoom(const FloorBuild& build, Vec2 p)
{
    for (const RoomBuild& room : build.rooms) {
        for (const WorldPolygon& poly : room.polygons) {
            if (!insidePolygon(p, poly.outline)) continue;
            bool inHole = false;
            for (const auto& hole : poly.holes) inHole = inHole || insidePolygon(p, hole);
            if (!inHole) return true;
        }
    }
    return false;
}

// The side of the wall the framing goes on: 1 the right, -1 the left. With no side set, the one that looks into no
// room, or the right when both or neither do.
double framedSide(const FloorBuild& build, const Wall& wall, const WallCurve& curve, const HalfTimber& timber)
{
    if (timber.side) return *timber.side == WallSide::Right ? 1.0 : -1.0;
    const double middle = curve.length / 2.0;
    const Vec2 p = pointAlong(curve, middle);
    const Vec2 n = rightOf(tangentAlong(curve, middle));
    const double reach = wall.thickness / 2.0 + kBuildFaceProbe;
    const bool right = inRoom(build, planToWorld(plus(p, n, reach)));
    const bool left = inRoom(build, planToWorld(plus(p, n, -reach)));
    return right && !left ? -1.0 : 1.0;
}

// Sorted values with those closer than gap to the one kept before them left out.
std::vector<double> spread(std::vector<double> values, double gap)
{
    std::sort(values.begin(), values.end());
    std::vector<double> out;
    for (double v : values) {
        if (out.empty() || v - out.back() >= gap - 1e-9) out.push_back(v);
    }
    return out;
}

// Adds values between each pair so no two neighbours are further apart than most.
std::vector<double> filled(const std::vector<double>& values, double most)
{
    std::vector<double> out;
    for (std::size_t i = 0; i < values.size(); ++i) {
        out.push_back(values[i]);
        if (i + 1 == values.size()) break;
        const double gap = values[i + 1] - values[i];
        if (gap <= most + 1e-9) continue;
        const int count = static_cast<int>(std::ceil(gap / most - 1e-9));
        for (int k = 1; k < count; ++k) out.push_back(values[i] + gap * k / count);
    }
    return out;
}

// An opening as seen on the framed face: its outline and the box round it, in face coordinates.
struct FaceOpening {
    Clipper2Lib::PathD outline;
    double u0 = 0.0;
    double u1 = 0.0;
    double v0 = 0.0;
    double v1 = 0.0;
};

// The face of one wall that is framed, in face coordinates, and how to place a point of it in the world.
struct FramedFace {
    WallCurve curve;
    double side = 1.0;
    double back = 0.0;  // the face, out from the centre line
    double front = 0.0; // the members' front
    double start = 0.0; // the face as built, along the wall
    double end = 0.0;
    double bottom = 0.0;
    double top = 0.0;
    double elevation = 0.0;
    std::vector<FaceOpening> openings;
    Clipper2Lib::PathsD blockers; // other walls standing on the face

    // A place on the plan u along the wall and w out from its centre line on the framed side.
    Vec2 planPoint(double u, double w) const
    {
        const double at = std::clamp(u, 0.0, curve.length);
        const Vec2 t = tangentAlong(curve, at);
        Vec2 p = pointAlong(curve, at);
        if (!curve.curved) p = plus(p, t, u - at);
        return plus(p, rightOf(t), side * w);
    }

    // A face point in the world, on the straight strip of the face from ua to ub, w out from the centre line.
    Vec3 world(Vec2 uv, double w, double ua, double ub) const
    {
        const Vec2 a = planPoint(ua, w);
        const Vec2 b = planPoint(ub, w);
        const double t = ub - ua > 1e-12 ? (uv.x - ua) / (ub - ua) : 0.0;
        const Vec2 at = planToWorld(plus(a, {b.x - a.x, b.y - a.y}, t));
        return {at.x, at.y, elevation + uv.y};
    }
};

// Works out the framed face of a wall. False when the wall's curve is not valid.
bool framedFace(const Floor& floor, const FloorBuild& build, const Wall& wall, const HalfTimber& timber, FramedFace& face)
{
    face.curve = wallCurve(floor, wall);
    if (!face.curve.valid || !(face.curve.length > 0.0)) return false;
    const WallCurve& curve = face.curve;
    const double length = curve.length;
    const double height = wallHeight(floor, wall);
    face.side = framedSide(build, wall, curve, timber);
    face.back = wall.thickness / 2.0;
    face.front = face.back + std::max(timber.depth, kHalfTimberFlushDepth);
    face.start = 0.0;
    face.end = length;
    face.bottom = timber.bottom;
    face.top = std::min(timber.top.value_or(height), height);
    face.elevation = build.elevation;

    if (!curve.curved) {
        const Vec2 origin = pointAlong(curve, 0.0);
        const Vec2 along = tangentAlong(curve, 0.0);
        const Vec2 across{rightOf(along).x * face.side, rightOf(along).y * face.side};
        double low = std::numeric_limits<double>::infinity();
        double high = -low;
        for (const std::vector<Vec2>& outline : wallOutline(floor, wall)) {
            for (const Vec2& p : outline) {
                const Vec2 d{p.x - origin.x, p.y - origin.y};
                if (std::fabs(dot2(d, across) - face.back) > 1e-6) continue;
                low = std::min(low, dot2(d, along));
                high = std::max(high, dot2(d, along));
            }
        }
        if (low < high) {
            face.start = low;
            face.end = high;
        }
        const double middle = (face.back + face.front) / 2.0;
        for (const Wall& other : floor.walls) {
            if (other.id == wall.id || other.kind == WallKind::Open) continue;
            const double otherHeight = wallHeight(floor, other);
            for (const std::vector<Vec2>& outline : wallOutline(floor, other)) {
                for (const auto& [u0, u1] : lineInside(outline, origin, along, across, middle)) {
                    face.blockers.push_back(faceBox(u0, -kBuildCutMargin, u1, otherHeight));
                }
            }
        }
    }

    for (const Opening& o : floor.openings) {
        if (o.wall != wall.id || !checkOpeningFit(floor, o).ok()) continue;
        const OpeningShape* shape = findOpeningShape(o.shape);
        if (!shape) continue;
        const std::optional<OpeningCorner> start = openingCorner(floor, o, HingeEnd::Start);
        const std::optional<OpeningCorner> end = openingCorner(floor, o, HingeEnd::End);
        FaceOpening made;
        made.u0 = o.offset - o.width / 2.0;
        made.u1 = o.offset + o.width / 2.0;
        made.v0 = o.sill;
        made.v1 = o.sill + o.height;
        for (const Vec2& uv : shape->outline(o.width, o.height)) {
            double u = o.offset + uv.x;
            double v = o.sill + uv.y;
            if (start && uv.x <= -o.width / 2.0 + 1e-9) u = -start->reach;
            if (end && uv.x >= o.width / 2.0 - 1e-9) u = length + end->reach;
            if (o.sill <= 1e-9 && uv.y <= 1e-9) v = -kBuildCutMargin;
            if (o.sill + o.height >= height - 1e-9 && uv.y >= o.height - 1e-9) v = height + kBuildCutMargin;
            made.outline.emplace_back(u, v);
        }
        if (start) made.u0 = -start->reach;
        if (end) made.u1 = length + end->reach;
        if (made.outline.size() >= 3) face.openings.push_back(std::move(made));
    }
    return true;
}

// Whether a box in face coordinates overlaps an opening or a wall standing on the face.
bool boxBlocked(const FramedFace& face, double u0, double v0, double u1, double v1)
{
    for (const FaceOpening& o : face.openings) {
        if (u0 < o.u1 - 1e-6 && u1 > o.u0 + 1e-6 && v0 < o.v1 - 1e-6 && v1 > o.v0 + 1e-6) return true;
    }
    for (const Clipper2Lib::PathD& blocker : face.blockers) {
        const double b0 = std::min(blocker[0].x, blocker[1].x);
        const double b1 = std::max(blocker[0].x, blocker[1].x);
        if (u0 < b1 - 1e-6 && u1 > b0 + 1e-6) return true;
    }
    return false;
}

// The posts along a face and the rails up it, as centre lines in face coordinates.
struct TimberGrid {
    std::vector<double> posts;
    std::vector<double> rails;
};

// Lays out the posts and rails: at the face's ends, at opening jambs and at most spacing apart; at the bottom, the
// top and every opening's sill and head line.
TimberGrid timberGrid(const FramedFace& face, const HalfTimber& timber)
{
    const double w = timber.memberWidth;
    TimberGrid grid;
    const double first = face.start + w / 2.0;
    const double last = face.end - w / 2.0;
    std::vector<double> posts{first, last};
    std::vector<double> rails{face.bottom + w / 2.0, face.top - w / 2.0};
    for (const FaceOpening& o : face.openings) {
        for (double u : {o.u0 - w / 2.0, o.u1 + w / 2.0}) {
            if (u > first + w - 1e-9 && u < last - w + 1e-9) posts.push_back(u);
        }
        for (double v : {o.v0 - w / 2.0, o.v1 + w / 2.0}) {
            if (v > face.bottom + 1.5 * w - 1e-9 && v < face.top - 1.5 * w + 1e-9) rails.push_back(v);
        }
    }
    grid.posts = filled(spread(posts, w), timber.spacing);
    grid.rails = filled(spread(rails, w), 1.5 * timber.spacing);
    return grid;
}

// The cells of the grid that hold no opening and no wall standing on the face, each reaching to the post and rail
// centre lines round it, or to the face's edge at its ends.
std::vector<TimberBay> openCells(const FramedFace& face, const TimberGrid& grid)
{
    std::vector<double> us = grid.posts;
    std::vector<double> vs = grid.rails;
    if (us.size() < 2 || vs.size() < 2) return {};
    us.front() = face.start;
    us.back() = face.end;
    vs.front() = face.bottom;
    vs.back() = face.top;
    std::vector<TimberBay> out;
    for (std::size_t j = 0; j + 1 < vs.size(); ++j) {
        for (std::size_t i = 0; i + 1 < us.size(); ++i) {
            if (boxBlocked(face, us[i], vs[j], us[i + 1], vs[j + 1])) continue;
            out.push_back({us[i], us[i + 1], vs[j], vs[j + 1]});
        }
    }
    return out;
}

// The members of a face as one area in face coordinates: posts, rails and the pattern's members in each free bay,
// kept to the face and cut by openings and walls standing on it.
Clipper2Lib::PathsD memberArea(const FramedFace& face, const TimberGrid& grid, const HalfTimber& timber,
                               const HalfTimberPattern* pattern)
{
    const double w = timber.memberWidth;
    Clipper2Lib::PathsD members;
    for (double u : grid.posts) members.push_back(faceBox(u - w / 2.0, face.bottom, u + w / 2.0, face.top));
    for (double v : grid.rails) members.push_back(faceBox(face.start, v - w / 2.0, face.end, v + w / 2.0));
    if (pattern) {
        for (std::size_t j = 0; j + 1 < grid.rails.size(); ++j) {
            for (std::size_t i = 0; i + 1 < grid.posts.size(); ++i) {
                TimberBay bay{grid.posts[i] + w / 2.0, grid.posts[i + 1] - w / 2.0, grid.rails[j] + w / 2.0,
                              grid.rails[j + 1] - w / 2.0};
                if (bay.right - bay.left < w || bay.top - bay.bottom < w) continue;
                if (boxBlocked(face, bay.left, bay.bottom, bay.right, bay.top)) continue;
                const Clipper2Lib::PathsD reach{faceBox(bay.left - w / 2.0, bay.bottom - w / 2.0, bay.right + w / 2.0, bay.top + w / 2.0)};
                for (const TimberMember& m : pattern->members(bay, timber)) {
                    const Clipper2Lib::PathD quad = memberQuad(m.start, m.end, w);
                    if (quad.empty()) continue;
                    for (Clipper2Lib::PathD& piece : clipped(Clipper2Lib::ClipType::Intersection, {quad}, reach)) {
                        members.push_back(std::move(piece));
                    }
                }
            }
        }
    }
    const Clipper2Lib::PathsD joined = clipped(Clipper2Lib::ClipType::Union, members, {});
    const Clipper2Lib::PathsD kept =
        clipped(Clipper2Lib::ClipType::Intersection, joined, {faceBox(face.start, face.bottom, face.end, face.top)});
    Clipper2Lib::PathsD cuts = face.blockers;
    for (const FaceOpening& o : face.openings) cuts.push_back(o.outline);
    return cuts.empty() ? kept : clipped(Clipper2Lib::ClipType::Difference, kept, cuts);
}

// Adds the faces of an area on the framed face to a part: the front, and the sides back to the wall face. A curved
// wall is followed in planar strips on its own segments.
void addMemberFaces(const FramedFace& face, const Clipper2Lib::PathsD& area, const std::string& slot, BuildPart& part)
{
    const WallCurve& curve = face.curve;
    std::vector<double> breaks{face.start};
    if (curve.curved) {
        const int count = arcSegmentCount(curve.radius, std::fabs(curve.sweep));
        for (int k = 1; k < count; ++k) {
            const double at = curve.length * k / count;
            if (at > face.start + 1e-6 && at < face.end - 1e-6) breaks.push_back(at);
        }
    }
    breaks.push_back(face.end);

    for (std::size_t k = 0; k + 1 < breaks.size(); ++k) {
        const double ua = breaks[k];
        const double ub = breaks[k + 1];
        const bool innerStart = k > 0;
        const bool innerEnd = k + 2 < breaks.size();
        const double mid = (ua + ub) / 2.0;
        const Vec3 out = minus3(face.world({mid, 0.0}, face.front, ua, ub), face.world({mid, 0.0}, face.back, ua, ub));
        const Clipper2Lib::PathsD strip{faceBox(ua, face.bottom - 1.0, ub, face.top + 1.0)};
        const Clipper2Lib::PathsD piece =
            breaks.size() == 2 ? area : clipped(Clipper2Lib::ClipType::Intersection, area, strip);

        // The side faces along every edge of a ring, except where a strip meets the next one.
        const auto sides = [&](const std::vector<Vec2>& ring) {
            for (std::size_t i = 0; i < ring.size(); ++i) {
                const Vec2 p = ring[i];
                const Vec2 q = ring[(i + 1) % ring.size()];
                if (innerStart && std::fabs(p.x - ua) < 1e-7 && std::fabs(q.x - ua) < 1e-7) continue;
                if (innerEnd && std::fabs(p.x - ub) < 1e-7 && std::fabs(q.x - ub) < 1e-7) continue;
                const double length = std::hypot(q.x - p.x, q.y - p.y);
                if (length < 1e-9) continue;
                PartFace side;
                side.slot = slot;
                side.outline = {face.world(p, face.back, ua, ub), face.world(q, face.back, ua, ub), face.world(q, face.front, ua, ub),
                                face.world(p, face.front, ua, ub)};
                const Vec2 middle{(p.x + q.x) / 2.0, (p.y + q.y) / 2.0};
                const Vec2 away{middle.x + (q.y - p.y) / length * 0.01, middle.y - (q.x - p.x) / length * 0.01};
                faceWay(side.outline, minus3(face.world(away, face.back, ua, ub), face.world(middle, face.back, ua, ub)));
                part.faces.push_back(std::move(side));
            }
        };

        for (const WorldPolygon& polygon : pg::polygonsOf(piece)) {
            PartFace front;
            front.slot = slot;
            for (const Vec2& p : polygon.outline) front.outline.push_back(face.world(p, face.front, ua, ub));
            faceWay(front.outline, out);
            for (const std::vector<Vec2>& hole : polygon.holes) {
                std::vector<Vec3> ring;
                for (const Vec2& p : hole) ring.push_back(face.world(p, face.front, ua, ub));
                faceWay(ring, {-out.x, -out.y, -out.z});
                front.holes.push_back(std::move(ring));
            }
            part.faces.push_back(std::move(front));
            sides(polygon.outline);
            for (const std::vector<Vec2>& hole : polygon.holes) sides(hole);
        }
    }
}

// The turn about Z, in radians, of an asset box whose own x runs along the world direction along and whose front
// (its own -y) faces the world direction out.
double boxTurn(Vec2 along, Vec2 out)
{
    if (along.y * out.x - along.x * out.y < 0.0) along = {-along.x, -along.y};
    return std::atan2(along.y, along.x);
}

// A warning about a wall's framing.
BuildProblem timberProblem(std::string code, std::string message, const Id& floor, const Id& wall)
{
    BuildProblem p;
    p.code = std::move(code);
    p.severity = BuildSeverity::Warning;
    p.message = std::move(message);
    p.floor = floor;
    p.object = wall;
    return p;
}

// Makes one part for each wall of a floor with half-timber framing: posts, rails and the pattern's members, or the
// bay asset in every free bay when it fits.
class HalfTimberParts final : public PartMaker {
public:
    std::string_view id() const override { return "half_timber"; }
    int order() const override { return 13; }
    std::vector<std::string> kinds() const override { return {"half_timber"}; }
    std::string_view exportGroup() const override { return "structure"; }
    bool listedFor(const Project& project) const override
    {
        for (const Floor& floor : project.plan.floors) {
            for (const Wall& wall : floor.walls) {
                if (wall.halfTimber) return true;
            }
        }
        return false;
    }

    // One part for each framed solid wall whose curve is valid.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.floors || input.floorIndex >= input.floors->size()) return out;
        const Floor& floor = *input.floor;
        const FloorBuild& build = (*input.floors)[input.floorIndex];
        for (const Wall& wall : floor.walls) {
            if (!wall.halfTimber) continue;
            if (!isSolidWall(wall)) {
                out.problems.push_back(timberProblem("half_timber_not_solid",
                                                     "Wall " + wall.id + " is not a solid wall, so its half-timber framing is left out.",
                                                     floor.id, wall.id));
                continue;
            }
            makeWall(input, floor, build, wall, out);
        }
        return out;
    }

private:
    // The framing of one wall, or its bay assets.
    static void makeWall(const PartInput& input, const Floor& floor, const FloorBuild& build, const Wall& wall, PartOutput& out)
    {
        const HalfTimber& timber = *wall.halfTimber;
        FramedFace face;
        if (!framedFace(floor, build, wall, timber, face)) return;
        const double w = timber.memberWidth;
        if (face.top - face.bottom < 2.0 * w - 1e-9 || face.end - face.start < 2.0 * w - 1e-9) {
            out.problems.push_back(timberProblem("half_timber_too_small",
                                                 "Wall " + wall.id + " is too short or too low for its half-timber framing, so it is left out.",
                                                 floor.id, wall.id));
            return;
        }
        const HalfTimberPattern* pattern = findHalfTimberPattern(timber.pattern);
        if (!pattern) {
            out.problems.push_back(timberProblem("half_timber_pattern_missing",
                                                 "The half-timber pattern " + timber.pattern + " of wall " + wall.id +
                                                     " is not known, so only its posts and rails are built.",
                                                 floor.id, wall.id));
        }
        const TimberGrid grid = timberGrid(face, timber);

        if (timber.asset) {
            const double depth = face.front - face.back;
            std::vector<PartAssetTarget> targets;
            for (const TimberBay& cell : openCells(face, grid)) {
                const double mid = (cell.left + cell.right) / 2.0;
                const Vec2 at = planToWorld(face.planPoint(mid, face.back + depth / 2.0));
                const Vec2 a = face.planPoint(cell.left, face.back);
                const Vec2 b = face.planPoint(cell.right, face.back);
                const Vec2 inner = planToWorld(face.planPoint(mid, face.back));
                const Vec2 outer = planToWorld(face.planPoint(mid, face.front));
                PartAssetTarget target;
                target.base = {at.x, at.y, face.elevation + cell.bottom};
                target.rotationZ = boxTurn(planToWorld({b.x - a.x, b.y - a.y}), {outer.x - inner.x, outer.y - inner.y});
                target.width = distance(a, b);
                target.depth = depth;
                target.height = cell.top - cell.bottom;
                targets.push_back(target);
            }
            if (!targets.empty()) {
                PartAssetFitResult fit = fitPartAsset(input, wall.id, "half_timber", "bay", timber.asset, PartAssetFit::Panel, targets);
                for (BuildProblem& p : fit.problems) out.problems.push_back(std::move(p));
                if (!fit.usePlynthPart) {
                    for (PartAssetPlacement& p : fit.placements) out.assets.push_back(std::move(p));
                    return;
                }
            }
        }

        BuildPart part;
        part.object = plain(floor.id) + "_" + plain(wall.id) + "_HalfTimber";
        part.kind = "half_timber";
        part.id = wall.id;
        part.bevel = false; // members can be thinner than the build's bevel
        part.uv = PartUv::World;
        const std::string slot = partSlot("Timber", "Fascia", timber.material).slot;
        addMemberFaces(face, memberArea(face, grid, timber, pattern), slot, part);
        if (part.faces.empty()) return;
        out.parts.push_back(std::move(part));
    }
};

const PartMakerRegistrar registrar(std::make_unique<HalfTimberParts>());

}

}

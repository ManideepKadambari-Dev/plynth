#include "plynth/core/BuildParts.h"
#include "plynth/core/Collision.h"
#include "plynth/core/Geometry.h"
#include "plynth/core/LogWalls.h"
#include "plynth/core/OpeningShapes.h"
#include "plynth/core/Openings.h"
#include "plynth/core/PartAssets.h"
#include "plynth/core/WallGeometry.h"

#include "PlanRingClean.h"
#include "parts/PartGeometry.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace plynth {

namespace {

namespace pg = partgeometry;

// Below this many radians between two walls at a point they run on in one line, not round a corner.
constexpr double kCornerAngle = 0.17;
// The sawn blocks that close a course round an opening are this share of the log size deep.
constexpr double kFillerDepth = 0.6;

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

// The unit direction from a to b; zero when they are the same place.
Vec2 unitFrom(Vec2 a, Vec2 b)
{
    const double length = std::hypot(b.x - a.x, b.y - a.y);
    if (length < 1e-12) return {};
    return {(b.x - a.x) / length, (b.y - a.y) / length};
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

// A box on the plan along the segment from a to b, half wide each side, as a world ring running anticlockwise.
std::vector<Vec2> boxRing(Vec2 a, Vec2 b, double half)
{
    const Vec2 n = rightOf(unitFrom(a, b));
    std::vector<Vec2> world;
    for (const Vec2& p : {plus(a, n, -half), plus(b, n, -half), plus(b, n, half), plus(a, n, half)}) world.push_back(planToWorld(p));
    return pg::anticlockwise(world);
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

// Which side of the wall looks out: 1 the right, -1 the left; the right when both or neither do.
double outsideSign(const FloorBuild& build, const Wall& wall, const WallCurve& curve)
{
    const double middle = curve.length / 2.0;
    const Vec2 p = pointAlong(curve, middle);
    const Vec2 n = rightOf(tangentAlong(curve, middle));
    const double reach = wall.thickness / 2.0 + kBuildFaceProbe;
    const bool right = inRoom(build, planToWorld(plus(p, n, reach)));
    const bool left = inRoom(build, planToWorld(plus(p, n, -reach)));
    return right && !left ? -1.0 : 1.0;
}

// A place on the plan u along the wall, reaching on in a straight line past either end.
Vec2 alongWall(const WallCurve& curve, double u)
{
    const double at = std::clamp(u, 0.0, curve.length);
    return plus(pointAlong(curve, at), tangentAlong(curve, at), u - at);
}

// The centre line of a log from a to b along the wall: the wall's own points between, straight past its ends.
std::vector<Vec2> logPath(const WallCurve& curve, double a, double b)
{
    if (!curve.curved) return {alongWall(curve, a), alongWall(curve, b)};
    std::vector<Vec2> out;
    if (a < 0.0) out.push_back(alongWall(curve, a));
    const double from = std::clamp(a, 0.0, curve.length);
    const double to = std::clamp(b, 0.0, curve.length);
    if (to - from > 1e-9) {
        for (const Vec2& p : curvePoints(curve, from, to)) {
            if (out.empty() || distance(out.back(), p) > 1e-9) out.push_back(p);
        }
    }
    if (b > curve.length) out.push_back(alongWall(curve, b));
    return out;
}

// How far the logs at one end of a wall reach past it: full for a log that crosses the corner, flush when it stops
// at the outside of the crossing wall, half for the half logs at the foot and top of a wall that starts half a
// course up. Negative values stop the logs short of the end.
struct EndReach {
    double full = 0.0;
    double flush = 0.0;
    double half = 0.0;
};

// One course of a wall: from bottom to top, built from the slice of the log profile between y0 and y1.
struct Course {
    double bottom = 0.0;
    double top = 0.0;
    double y0 = 0.0;
    double y1 = 0.0;
    bool half = false;
};

// What a log wall is built from, resolved for one wall.
struct LogWallInfo {
    const Wall* wall = nullptr;
    std::size_t index = 0; // in the floor's wall list
    WallCurve curve;
    LogWall log;
    const LogProfile* profile = nullptr;
    const LogNotch* notch = nullptr;
    double height = 0.0;
    bool shifted = false; // its courses start half a course up
    EndReach start;       // past the wall's from end
    EndReach end;         // past the wall's to end
};

// Two log walls meeting round a corner at a point.
struct LogCorner {
    Id point;
    std::size_t owner = 0; // the earlier wall in the floor's list, which decides the joint
    std::size_t other = 0;
    bool ownerAtStart = false;
    bool otherAtStart = false;
    bool swapped = false;  // a corner asset stands over it
    double half = 0.0;     // half the side of the box the crossing fills
};

// How many courses a wall has.
int courseCount(const LogWallInfo& info)
{
    return std::max(1, static_cast<int>(std::ceil(info.height / info.log.size - 1e-9)));
}

// Whether a wall's courses start half a course up: walls running more along y than x do.
bool startsHalfUp(const LogWallInfo& info)
{
    const Vec2 chord = unitFrom(info.curve.from, info.curve.to);
    return std::fabs(chord.y) > std::fabs(chord.x) + 1e-9 && courseCount(info) > 1;
}

// The courses of a wall from bottom to top. A wall that starts half a course up has a sawn half log at the foot (the
// top half of a log, flat side down) and at the top (the bottom half, flat side up), so its logs lie between the logs
// of the walls they cross.
std::vector<Course> coursesOf(const LogWallInfo& info)
{
    const double size = info.log.size;
    const int count = courseCount(info);
    const double step = info.height / count;
    std::vector<Course> out;
    if (!info.shifted) {
        for (int k = 0; k < count; ++k) out.push_back({step * k, step * (k + 1), 0.0, size, false});
        return out;
    }
    out.push_back({0.0, step / 2.0, size / 2.0, size, true});
    for (int k = 0; k + 1 < count; ++k) out.push_back({step / 2.0 + step * k, step / 2.0 + step * (k + 1), 0.0, size, false});
    out.push_back({info.height - step / 2.0, info.height, 0.0, size / 2.0, true});
    return out;
}

// The part of a log profile between heights y0 and y1, as a ring running the same way. Empty when too little is left.
std::vector<Vec2> profileSlice(const std::vector<Vec2>& profile, double y0, double y1)
{
    const auto clip = [](const std::vector<Vec2>& ring, double y, bool keepAbove) {
        const auto inside = [&](Vec2 p) { return keepAbove ? p.y >= y - 1e-12 : p.y <= y + 1e-12; };
        std::vector<Vec2> out;
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const Vec2 a = ring[i];
            const Vec2 b = ring[(i + 1) % ring.size()];
            if (inside(a)) out.push_back(a);
            if (inside(a) != inside(b)) {
                const double t = (y - a.y) / (b.y - a.y);
                out.push_back({a.x + (b.x - a.x) * t, y});
            }
        }
        return out;
    };
    std::vector<Vec2> ring = clip(clip(profile, y0, true), y1, false);
    std::vector<Vec2> out;
    for (const Vec2& p : ring) {
        if (out.empty() || distance(out.back(), p) > 1e-9) out.push_back(p);
    }
    while (out.size() > 1 && distance(out.front(), out.back()) <= 1e-9) out.pop_back();
    if (out.size() < 3 || std::fabs(signedArea(out)) < 1e-10) return {};
    return out;
}

// The lowest roof face of the floor above a world point. Empty when no roof face is over it.
std::optional<double> roofAbove(const FloorBuild& build, Vec2 p)
{
    std::optional<double> lowest;
    for (const RoofBuild& roof : build.roofs) {
        for (const RoofFace& face : roof.faces) {
            if (face.part != RoofPart::Underside && face.part != RoofPart::Covering) continue;
            if (face.outline.size() < 3) continue;
            const Vec3 n = ringNormal(face.outline);
            const double length = std::sqrt(dot3(n, n));
            if (!(length > 0.0) || std::fabs(n.z) < 1e-6 * length) continue;
            std::vector<Vec2> flat;
            for (const Vec3& q : face.outline) flat.push_back({q.x, q.y});
            if (!insidePolygon(p, flat)) continue;
            bool inHole = false;
            for (const std::vector<Vec3>& hole : face.holes) {
                std::vector<Vec2> ring;
                for (const Vec3& q : hole) ring.push_back({q.x, q.y});
                inHole = inHole || insidePolygon(p, ring);
            }
            if (inHole) continue;
            const Vec3& o = face.outline.front();
            const double z = o.z - (n.x * (p.x - o.x) + n.y * (p.y - o.y)) / n.z;
            if (!lowest || z < *lowest) lowest = z;
        }
    }
    return lowest;
}

// Whether the logs of a course would reach into the roof where they stick out past the crossing wall: the stretch
// from flush to reach past the wall end, across the whole log, is checked against the roof faces above it.
bool logEndHitsRoof(const FloorBuild& build, const WallCurve& curve, bool atStart, double flush, double reach,
                    double size, double topZ)
{
    for (const double r : {(flush + reach) / 2.0, reach}) {
        const double u = atStart ? -r : curve.length + r;
        const double at = std::clamp(u, 0.0, curve.length);
        const Vec2 centre = alongWall(curve, u);
        const Vec2 across = rightOf(tangentAlong(curve, at));
        for (const double side : {-0.5, 0.0, 0.5}) {
            const std::optional<double> roof = roofAbove(build, planToWorld(plus(centre, across, side * size)));
            if (roof && topZ > *roof + 1e-6) return true;
        }
    }
    return false;
}

// The outlines of the openings of a wall that fit it, in face coordinates.
std::vector<Clipper2Lib::PathD> openingOutlines(const Floor& floor, const Wall& wall)
{
    std::vector<Clipper2Lib::PathD> out;
    for (const Opening& o : floor.openings) {
        if (o.wall != wall.id || !checkOpeningFit(floor, o).ok()) continue;
        const OpeningShape* shape = findOpeningShape(o.shape);
        if (!shape) continue;
        Clipper2Lib::PathD outline;
        for (const Vec2& uv : shape->outline(o.width, o.height)) outline.emplace_back(o.offset + uv.x, o.sill + uv.y);
        if (outline.size() >= 3) out.push_back(std::move(outline));
    }
    return out;
}

// The stretches along the wall where an opening cuts a course from bottom to top, each with the opening's outline.
struct CourseCut {
    double u0 = 0.0;
    double u1 = 0.0;
    std::size_t opening = 0;
};

// Where the openings cut one course.
std::vector<CourseCut> courseCuts(const std::vector<Clipper2Lib::PathD>& openings, double bottom, double top)
{
    std::vector<CourseCut> out;
    const Clipper2Lib::PathsD band{faceBox(-1e4, bottom + 1e-6, 1e4, top - 1e-6)};
    for (std::size_t i = 0; i < openings.size(); ++i) {
        const Clipper2Lib::PathsD inside = clipped(Clipper2Lib::ClipType::Intersection, {openings[i]}, band);
        if (std::fabs(pg::areaOf(inside)) < 1e-8) continue;
        double low = 1e9;
        double high = -1e9;
        for (const Clipper2Lib::PathD& path : inside) {
            for (const Clipper2Lib::PointD& p : path) {
                low = std::min(low, p.x);
                high = std::max(high, p.x);
            }
        }
        if (high > low) out.push_back({low, high, i});
    }
    return out;
}

// The stretches of [from, to] left after taking the cuts out.
std::vector<std::pair<double, double>> logPieces(double from, double to, const std::vector<CourseCut>& cuts)
{
    std::vector<std::pair<double, double>> gaps;
    for (const CourseCut& c : cuts) gaps.emplace_back(c.u0, c.u1);
    std::sort(gaps.begin(), gaps.end());
    std::vector<std::pair<double, double>> out;
    double at = from;
    for (const auto& [g0, g1] : gaps) {
        if (g0 > at + 1e-3) out.emplace_back(at, std::min(g0, to));
        at = std::max(at, g1);
        if (at >= to) break;
    }
    if (to > at + 1e-3) out.emplace_back(at, to);
    return out;
}

// Adds an area in face coordinates, raised across the wall from w0 to w1 (out from the centre line toward the
// outside), as front, back and side faces. The area lies between ua and ub along the wall, mapped on the straight
// line between those places.
void addBlock(const WallCurve& curve, double outside, double base, const Clipper2Lib::PathsD& area, double ua, double ub,
              double w0, double w1, const std::string& slot, BuildPart& part)
{
    const auto world = [&](Vec2 uv, double w) {
        const Vec2 a = alongWall(curve, ua);
        const Vec2 b = alongWall(curve, ub);
        const double t = ub - ua > 1e-12 ? (uv.x - ua) / (ub - ua) : 0.0;
        const Vec2 on = plus(a, {b.x - a.x, b.y - a.y}, t);
        const Vec2 across = rightOf(unitFrom(a, b));
        const Vec2 at = planToWorld(plus(on, across, outside * w));
        return Vec3{at.x, at.y, base + uv.y};
    };
    const double mid = (ua + ub) / 2.0;
    const Vec3 out = minus3(world({mid, 0.0}, w1), world({mid, 0.0}, w0));
    const auto sides = [&](const std::vector<Vec2>& ring) {
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const Vec2 p = ring[i];
            const Vec2 q = ring[(i + 1) % ring.size()];
            const double length = std::hypot(q.x - p.x, q.y - p.y);
            if (length < 1e-9) continue;
            PartFace side;
            side.slot = slot;
            side.outline = {world(p, w0), world(q, w0), world(q, w1), world(p, w1)};
            const Vec2 middle{(p.x + q.x) / 2.0, (p.y + q.y) / 2.0};
            const Vec2 away{middle.x + (q.y - p.y) / length * 0.01, middle.y - (q.x - p.x) / length * 0.01};
            faceWay(side.outline, minus3(world(away, w0), world(middle, w0)));
            part.faces.push_back(std::move(side));
        }
    };
    for (const WorldPolygon& polygon : pg::polygonsOf(area)) {
        for (const double w : {w0, w1}) {
            PartFace face;
            face.slot = slot;
            const Vec3 facing = w == w1 ? out : Vec3{-out.x, -out.y, -out.z};
            for (const Vec2& p : polygon.outline) face.outline.push_back(world(p, w));
            faceWay(face.outline, facing);
            for (const std::vector<Vec2>& hole : polygon.holes) {
                std::vector<Vec3> ring;
                for (const Vec2& p : hole) ring.push_back(world(p, w));
                faceWay(ring, {-facing.x, -facing.y, -facing.z});
                face.holes.push_back(std::move(ring));
            }
            part.faces.push_back(std::move(face));
        }
        sides(polygon.outline);
        for (const std::vector<Vec2>& hole : polygon.holes) sides(hole);
    }
}

// A warning about a log wall.
BuildProblem logProblem(std::string code, std::string message, const Id& floor, const Id& wall)
{
    BuildProblem p;
    p.code = std::move(code);
    p.severity = BuildSeverity::Warning;
    p.message = std::move(message);
    p.floor = floor;
    p.object = wall;
    return p;
}

// Makes one part for each log wall of a floor: the logs of every course swept along the wall, crossing at the
// corners, cut at its openings, with a collision box per log; and the corner assets that replace crossings.
class LogWallParts final : public PartMaker {
public:
    std::string_view id() const override { return "log_walls"; }
    int order() const override { return 11; }
    std::vector<std::string> kinds() const override { return {"log_wall"}; }
    std::string_view exportGroup() const override { return "structure"; }
    bool listedFor(const Project& project) const override
    {
        for (const Floor& floor : project.plan.floors) {
            for (const Wall& wall : floor.walls) {
                if (wall.kind == WallKind::Log) return true;
            }
        }
        return false;
    }

    // One part for each log wall whose curve is valid.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.floors || input.floorIndex >= input.floors->size()) return out;
        const Floor& floor = *input.floor;
        const FloorBuild& build = (*input.floors)[input.floorIndex];

        std::map<std::size_t, LogWallInfo> walls;
        for (std::size_t i = 0; i < floor.walls.size(); ++i) {
            const Wall& wall = floor.walls[i];
            if (wall.kind != WallKind::Log) continue;
            LogWallInfo info;
            info.wall = &wall;
            info.index = i;
            info.curve = wallCurve(floor, wall);
            if (!info.curve.valid || !(info.curve.length > 0.0)) continue;
            info.log = wall.log.value_or(LogWall{});
            info.profile = findLogProfile(info.log.profile);
            if (!info.profile) {
                out.problems.push_back(logProblem("log_profile_missing",
                                                  "The log profile " + info.log.profile + " of wall " + wall.id +
                                                      " is not known, so round logs are built.",
                                                  floor.id, wall.id));
                info.profile = findLogProfile("round");
            }
            info.notch = findLogNotch(info.log.notch);
            if (!info.notch) {
                out.problems.push_back(logProblem("log_notch_missing",
                                                  "The log notch " + info.log.notch + " of wall " + wall.id +
                                                      " is not known, so its logs cross at the corners.",
                                                  floor.id, wall.id));
            }
            if (!info.profile) continue;
            info.height = wallHeight(floor, wall);
            info.shifted = startsHalfUp(info);
            walls[i] = info;
        }
        if (walls.empty()) return out;

        std::vector<LogCorner> corners = findCorners(floor, walls);
        placeCornerAssets(input, floor, build, walls, corners, out);
        for (const LogCorner& c : corners) {
            LogWallInfo& owner = walls.at(c.owner);
            LogWallInfo& other = walls.at(c.other);
            EndReach ownerReach{-c.half, -c.half, -c.half};
            EndReach otherReach{-c.half, -c.half, -c.half};
            if (!c.swapped) {
                const bool crosses = !owner.notch || owner.notch->crosses();
                if (crosses) {
                    // A half log stops against the full log of the crossing wall, unless that wall has half logs too.
                    ownerReach.full = other.log.size / 2.0 + owner.log.overhang;
                    ownerReach.flush = other.log.size / 2.0;
                    ownerReach.half = other.shifted ? ownerReach.full : -other.log.size / 2.0;
                    otherReach.full = owner.log.size / 2.0 + other.log.overhang;
                    otherReach.flush = owner.log.size / 2.0;
                    otherReach.half = owner.shifted ? otherReach.full : -owner.log.size / 2.0;
                } else {
                    const double through = other.log.size / 2.0;
                    const double against = -owner.log.size / 2.0;
                    ownerReach = {through, through, through};
                    otherReach = {against, against, against};
                }
            }
            (c.ownerAtStart ? owner.start : owner.end) = ownerReach;
            (c.otherAtStart ? other.start : other.end) = otherReach;
        }
        for (const auto& [index, info] : walls) makeWall(input, floor, build, info, out);
        return out;
    }

private:
    // The corners where exactly two log walls meet at a point and do not run on in one line.
    static std::vector<LogCorner> findCorners(const Floor& floor, const std::map<std::size_t, LogWallInfo>& walls)
    {
        std::map<Id, std::vector<std::pair<std::size_t, bool>>> ends;
        for (std::size_t i = 0; i < floor.walls.size(); ++i) {
            ends[floor.walls[i].from].emplace_back(i, true);
            ends[floor.walls[i].to].emplace_back(i, false);
        }
        std::vector<LogCorner> out;
        for (const auto& [point, touching] : ends) {
            if (touching.size() != 2) continue;
            const auto a = walls.find(touching[0].first);
            const auto b = walls.find(touching[1].first);
            if (a == walls.end() || b == walls.end() || a->first == b->first) continue;
            const auto away = [](const LogWallInfo& info, bool atStart) {
                const Vec2 t = tangentAlong(info.curve, atStart ? 0.0 : info.curve.length);
                return atStart ? t : Vec2{-t.x, -t.y};
            };
            const Vec2 da = away(a->second, touching[0].second);
            const Vec2 db = away(b->second, touching[1].second);
            const double angle = std::atan2(std::fabs(da.x * db.y - da.y * db.x), da.x * db.x + da.y * db.y);
            if (angle > std::acos(-1.0) - kCornerAngle) continue;
            LogCorner c;
            c.point = point;
            const bool firstOwns = touching[0].first < touching[1].first;
            c.owner = firstOwns ? touching[0].first : touching[1].first;
            c.other = firstOwns ? touching[1].first : touching[0].first;
            c.ownerAtStart = firstOwns ? touching[0].second : touching[1].second;
            c.otherAtStart = firstOwns ? touching[1].second : touching[0].second;
            const LogWallInfo& owner = walls.at(c.owner);
            const LogWallInfo& other = walls.at(c.other);
            const bool crosses = !owner.notch || owner.notch->crosses();
            c.half = std::max(owner.log.size, other.log.size) / 2.0 + (crosses ? owner.log.overhang : 0.0);
            out.push_back(c);
        }
        return out;
    }

    // Fits each owner wall's corner asset over the corners it owns; the corners it fits are marked swapped.
    static void placeCornerAssets(const PartInput& input, const Floor& floor, const FloorBuild& build,
                                  const std::map<std::size_t, LogWallInfo>& walls, std::vector<LogCorner>& corners, PartOutput& out)
    {
        std::set<std::size_t> owners;
        for (const LogCorner& c : corners) owners.insert(c.owner);
        for (const std::size_t owner : owners) {
            const LogWallInfo& info = walls.at(owner);
            if (!info.log.cornerAsset) continue;
            std::vector<PartAssetTarget> targets;
            std::vector<std::size_t> which;
            for (std::size_t k = 0; k < corners.size(); ++k) {
                const LogCorner& c = corners[k];
                if (c.owner != owner) continue;
                const Point* point = findPoint(floor, c.point);
                if (!point) continue;
                const Vec2 at = planToWorld(positionOf(*point));
                const Vec2 along = planToWorld(tangentAlong(info.curve, c.ownerAtStart ? 0.0 : info.curve.length));
                PartAssetTarget target;
                target.base = {at.x, at.y, build.elevation};
                target.rotationZ = std::atan2(along.y, along.x);
                target.width = 2.0 * c.half;
                target.depth = 2.0 * c.half;
                target.height = std::max(info.height, walls.at(c.other).height);
                targets.push_back(target);
                which.push_back(k);
            }
            if (targets.empty()) continue;
            PartAssetFitResult fit =
                fitPartAsset(input, info.wall->id, "log_wall", "corner", info.log.cornerAsset, PartAssetFit::Box, targets);
            for (BuildProblem& p : fit.problems) out.problems.push_back(std::move(p));
            if (fit.usePlynthPart) continue;
            for (PartAssetPlacement& p : fit.placements) out.assets.push_back(std::move(p));
            for (const std::size_t k : which) corners[k].swapped = true;
        }
    }

    // The logs of one wall, course by course.
    static void makeWall(const PartInput& input, const Floor& floor, const FloorBuild& build, const LogWallInfo& info, PartOutput& out)
    {
        const Wall& wall = *info.wall;
        const WallCurve& curve = info.curve;
        const double size = info.log.size;
        const double base = build.elevation;
        const double outside = outsideSign(build, wall, curve);
        const std::vector<Vec2> profile = info.profile->section(size);
        const std::vector<Clipper2Lib::PathD> openings = openingOutlines(floor, wall);
        const std::string slot = partSlot("Logs", "Stair", info.log.material).slot;
        (void)input;

        BuildPart part;
        part.object = plain(floor.id) + "_" + plain(wall.id) + "_Logs";
        part.kind = "log_wall";
        part.id = wall.id;
        part.bevel = false; // logs cross and meet in many places a bevel cannot follow
        part.uv = PartUv::Along;

        for (const Course& course : coursesOf(info)) {
            const double bottom = course.bottom;
            const double top = course.top;
            const double scale = (top - bottom) / (course.y1 - course.y0);
            // Sweeps the slice of the profile from y0 to y1 along the wall from a to b, mapped as the course maps it.
            const auto sweepLog = [&](double a, double b, double y0, double y1) {
                const std::vector<Vec2> section =
                    y0 <= course.y0 && y1 >= course.y1 && !course.half ? profile : profileSlice(profile, y0, y1);
                const std::vector<Vec2> path = logPath(curve, a, b);
                if (section.empty() || path.size() < 2) return;
                PartSweep sweep;
                sweep.slot = slot;
                for (std::size_t i = 0; i < path.size(); ++i) {
                    const Vec2 t = unitFrom(path[i == 0 ? 0 : i - 1], path[i + 1 == path.size() ? i : i + 1]);
                    const Vec2 across = rightOf(t);
                    std::vector<Vec3> ring;
                    for (const Vec2& s : section) {
                        const Vec2 at = planToWorld(plus(path[i], across, outside * s.x));
                        ring.push_back({at.x, at.y, base + bottom + (s.y - course.y0) * scale});
                    }
                    sweep.sweep.sections.push_back(std::move(ring));
                }
                part.sweeps.push_back(std::move(sweep));
                const double low = base + bottom + (y0 - course.y0) * scale;
                const double high = base + bottom + (y1 - course.y0) * scale;
                for (std::size_t i = 0; i + 1 < path.size(); ++i) {
                    part.collision.push_back({boxRing(path[i], path[i + 1], size / 2.0), low, high});
                }
            };
            // How far this course reaches past one end: logs that would run into the roof stop flush.
            const auto reachAt = [&](const EndReach& r, bool atStart) {
                const double wanted = course.half ? r.half : r.full;
                if (wanted > r.flush + 1e-9 && logEndHitsRoof(build, curve, atStart, r.flush, wanted, size, base + top)) {
                    return r.flush;
                }
                return wanted;
            };
            const double from = -reachAt(info.start, true);
            const double to = curve.length + reachAt(info.end, false);

            const std::vector<CourseCut> cuts = courseCuts(openings, bottom, top);
            for (const auto& [a, b] : logPieces(from, to, cuts)) sweepLog(a, b, course.y0, course.y1);

            // The rest of the course round each opening that cuts it: sawn logs above and below a straight edged
            // opening, flat sawn blocks round any other shape.
            for (const CourseCut& cut : cuts) {
                const Clipper2Lib::PathsD block =
                    clipped(Clipper2Lib::ClipType::Difference, {faceBox(cut.u0, bottom, cut.u1, top)}, {openings[cut.opening]});
                if (std::fabs(pg::areaOf(block)) < 1e-6) continue;
                const std::vector<WorldPolygon> pieces = pg::polygonsOf(block);
                const bool square = std::all_of(pieces.begin(), pieces.end(), [](const WorldPolygon& piece) {
                    if (!piece.holes.empty()) return false;
                    double u0 = 1e9;
                    double u1 = -1e9;
                    double v0 = 1e9;
                    double v1 = -1e9;
                    for (const Vec2& p : piece.outline) {
                        u0 = std::min(u0, p.x);
                        u1 = std::max(u1, p.x);
                        v0 = std::min(v0, p.y);
                        v1 = std::max(v1, p.y);
                    }
                    return std::fabs(std::fabs(signedArea(piece.outline)) - (u1 - u0) * (v1 - v0)) < 1e-7;
                });
                if (square) {
                    for (const WorldPolygon& piece : pieces) {
                        double v0 = 1e9;
                        double v1 = -1e9;
                        for (const Vec2& p : piece.outline) {
                            v0 = std::min(v0, p.y);
                            v1 = std::max(v1, p.y);
                        }
                        if (v1 - v0 < 1e-6) continue;
                        sweepLog(cut.u0, cut.u1, course.y0 + (v0 - bottom) / scale, course.y0 + (v1 - bottom) / scale);
                    }
                    continue;
                }
                const double half = size * kFillerDepth / 2.0;
                addBlock(curve, outside, base, block, cut.u0, cut.u1, -half, half, slot, part);
                for (const WorldPolygon& piece : pieces) {
                    double u0 = 1e9;
                    double u1 = -1e9;
                    double v0 = 1e9;
                    double v1 = -1e9;
                    for (const Vec2& p : piece.outline) {
                        u0 = std::min(u0, p.x);
                        u1 = std::max(u1, p.x);
                        v0 = std::min(v0, p.y);
                        v1 = std::max(v1, p.y);
                    }
                    if (u1 - u0 < 1e-6 || v1 - v0 < 1e-6) continue;
                    part.collision.push_back({boxRing(alongWall(curve, u0), alongWall(curve, u1), half), base + v0, base + v1});
                }
            }
        }
        if (part.sweeps.empty() && part.faces.empty()) {
            out.problems.push_back(logProblem("log_wall_empty", "Wall " + wall.id + " has no room left for logs, so it is left out.",
                                              floor.id, wall.id));
            return;
        }
        out.parts.push_back(std::move(part));
    }
};

const PartMakerRegistrar registrar(std::make_unique<LogWallParts>());

}

}

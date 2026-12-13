#include "plynth/core/Ruins.h"

#include "ClipperInclude.h"
#include "PlanRingClean.h"
#include "parts/PartRings.h"
#include "parts/RoofCuts.h"
#include "plynth/core/Columns.h"
#include "plynth/core/Geometry.h"
#include "plynth/core/Openings.h"
#include "plynth/core/Roofs.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/SeededChoice.h"
#include "plynth/core/StairCores.h"
#include "plynth/core/Stairs.h"
#include "plynth/core/Storeys.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace plynth {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kEndKeep = 0.4;        // metres of wall kept whole at each end
constexpr double kJunctionKeep = 0.35;  // metres kept whole each side of a wall that meets this one
constexpr double kJagStep = 0.12;       // metres between the points of a broken edge
constexpr double kLintelKeep = 0.15;    // metres of wall kept over a round break
constexpr double kStumpShare = 0.15;    // the least share of its height a wall keeps under a top break
constexpr double kOpeningClear = 0.1;   // metres a round break keeps from another opening
constexpr double kLeastWiden = 0.05;    // a round break widens an opening at least this much on every side
constexpr double kRoofHoleInset = 0.4;  // metres a roof hole keeps inside its section
constexpr double kSlabHoleInset = 1.0;  // metres a hole between floors keeps from the walls of both floors
constexpr double kStairClear = 0.4;     // metres a hole keeps from a stair or a core
constexpr double kItemClear = 0.2;      // metres a hole keeps from an item of the floor above
constexpr double kGapReach = 0.06;      // metres a gap reaches past each wall face
constexpr double kGapColumn = 0.2;      // metres along the wall of one collision column
constexpr double kGapTop = 1000.0;      // metres over a top break: open to the sky
constexpr double kRimStep = 0.2;        // metres between the points of a roof rim
constexpr int kTries = 8;               // places tried for one hole
// The least heap radius. Heaps stay within about three times of each other in size, so one rubble asset fits them
// all (PartAssets.h scales it from half to double).
constexpr double kHeapLeast = 0.35;

// Repeatable numbers for one choice: splitmix64 started from the score of the seed and key (SeededChoice.h), so the
// same seed and key give the same numbers on every machine.
class Dice {
public:
    Dice(const Ruin& ruin, const std::string& key)
        : state_(choiceScore(static_cast<std::uint32_t>(ruin.seed), key, "ruin"))
    {
    }

    // A number from 0 up to 1.
    double unit() { return static_cast<double>(next() >> 11) / 9007199254740992.0; }

    // A number from low up to high.
    double between(double low, double high) { return low + (high - low) * unit(); }

private:
    std::uint64_t next()
    {
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    std::uint64_t state_;
};

// A point moved along a direction.
Vec2 moved(Vec2 p, Vec2 direction, double by)
{
    return {p.x + direction.x * by, p.y + direction.y * by};
}

// A stretch of a wall, as distances along its centre line.
struct Span {
    double from = 0.0;
    double to = 0.0;
};

// Says whether a stretch overlaps none of the taken ones.
bool clearOf(const std::vector<Span>& taken, double from, double to)
{
    for (const Span& s : taken) {
        if (from < s.to && to > s.from) return false;
    }
    return true;
}

// What a break needs to know about its wall.
struct WallFrame {
    const Wall* wall = nullptr;
    WallCurve curve;
    double half = 0.0;
    double height = 0.0;
    double level = 0.0;
    double low = 0.0;  // the first distance a break may use
    double high = 0.0; // the last
    std::vector<Span> taken;
};

// The plan point beside a wall's centre line at a distance along it, across metres toward its right side.
Vec2 besideWall(const WallCurve& curve, double s, double across)
{
    return moved(pointAlong(curve, s), rightOf(tangentAlong(curve, s)), across);
}

// The world point beside a wall's centre line, at world height z.
Vec3 wallPoint(const WallCurve& curve, double s, double across, double z)
{
    const Vec2 w = planToWorld(besideWall(curve, s, across));
    return {w.x, w.y, z};
}

// The frame of a solid wall a break can use: where along it breaks may go, kept clear of its ends and of the walls
// that meet it. Empty for a wall that is not solid, cannot be worked out or is too short.
std::optional<WallFrame> frameOf(const Floor& floor, const Wall& wall, double level)
{
    if (!isSolidWall(wall)) return std::nullopt;
    const WallPath path = wallPath(floor, wall);
    if (!path.curve.valid || path.centreLine.size() < 2) return std::nullopt;
    WallFrame f;
    f.wall = &wall;
    f.curve = path.curve;
    f.half = wall.thickness / 2.0;
    f.height = wallHeight(floor, wall);
    f.level = level;
    const double keep = std::max(kEndKeep, wall.thickness);
    f.low = path.startTrim + keep;
    f.high = path.curve.length - path.endTrim - keep;
    if (f.high - f.low < 0.3) return std::nullopt;
    for (const Wall& other : floor.walls) {
        if (other.id == wall.id) continue;
        for (const Id& end : {other.from, other.to}) {
            const Point* point = findPoint(floor, end);
            if (!point) continue;
            const CurveProjection hit = projectOntoCurve(positionOf(*point), f.curve);
            if (hit.distance > f.half + other.thickness / 2.0 + 0.05) continue;
            const double reach = other.thickness / 2.0 + kJunctionKeep;
            f.taken.push_back({hit.offset - reach, hit.offset + reach});
        }
    }
    return f;
}

// The ring with a point added wherever two in a row are further apart along the wall than step.
std::vector<Vec2> densified(const std::vector<Vec2>& ring, double step)
{
    std::vector<Vec2> out;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2 a = ring[i];
        const Vec2 b = ring[(i + 1) % ring.size()];
        out.push_back(a);
        const int parts = static_cast<int>(std::ceil(std::fabs(b.x - a.x) / step));
        for (int k = 1; k < parts; ++k) {
            const double t = static_cast<double>(k) / parts;
            out.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t});
        }
    }
    return out;
}

// The cutter of a break from its flat ring of (distance along the wall, world Z) points.
WallBreak breakOf(const WallFrame& f, const std::vector<Vec2>& ring)
{
    WallBreak b;
    b.wall = f.wall->id;
    b.outline = f.curve.curved ? densified(ring, kJagStep) : ring;
    b.thickness = f.wall->thickness;
    const double reach = f.half + kBuildCutMargin;
    for (const Vec2& p : b.outline) {
        b.right.push_back(wallPoint(f.curve, p.x, reach, p.y));
        b.left.push_back(wallPoint(f.curve, p.x, -reach, p.y));
    }
    return b;
}

// The convex area of a wall's band between two distances along it, reaching kGapReach past each face, in world X
// and Y, anticlockwise.
std::vector<Vec2> gapArea(const WallFrame& f, double from, double to)
{
    const double reach = f.half + kGapReach;
    std::vector<Vec2> ring{planToWorld(besideWall(f.curve, from, reach)), planToWorld(besideWall(f.curve, to, reach)),
                           planToWorld(besideWall(f.curve, to, -reach)), planToWorld(besideWall(f.curve, from, -reach))};
    if (signedArea(ring) < 0.0) std::reverse(ring.begin(), ring.end());
    return ring;
}

// The height of a polyline of (distance, Z) points, sorted by distance, at a distance along it.
double heightOn(const std::vector<Vec2>& line, double s)
{
    if (line.empty()) return 0.0;
    if (s <= line.front().x) return line.front().y;
    for (std::size_t i = 1; i < line.size(); ++i) {
        if (s <= line[i].x) {
            const double run = line[i].x - line[i - 1].x;
            const double t = run > 1e-12 ? (s - line[i - 1].x) / run : 1.0;
            return line[i - 1].y + (line[i].y - line[i - 1].y) * t;
        }
    }
    return line.back().y;
}

// Adds the gaps of a top break: columns along it, each open from the highest point of the broken edge over it up.
void addTopGaps(const WallFrame& f, const std::vector<Vec2>& bottom, std::vector<RuinGap>& gaps)
{
    const double from = bottom.front().x;
    const double to = bottom.back().x;
    const int columns = std::max(1, static_cast<int>(std::ceil((to - from) / kGapColumn)));
    for (int k = 0; k < columns; ++k) {
        const double a = from + (to - from) * k / columns;
        const double b = from + (to - from) * (k + 1) / columns;
        double z = std::max(heightOn(bottom, a), heightOn(bottom, b));
        for (const Vec2& p : bottom) {
            if (p.x > a && p.x < b) z = std::max(z, p.y);
        }
        gaps.push_back({gapArea(f, a, b), z, kGapTop, true});
    }
}

// Adds the gaps of an open stretch from bottom to top: one area on a straight wall, columns on a curved one.
void addSpanGaps(const WallFrame& f, double from, double to, double bottom, double top, bool trim,
                 std::vector<RuinGap>& gaps)
{
    const int columns = f.curve.curved ? std::max(1, static_cast<int>(std::ceil((to - from) / kGapColumn))) : 1;
    for (int k = 0; k < columns; ++k) {
        const double a = from + (to - from) * k / columns;
        const double b = from + (to - from) * (k + 1) / columns;
        gaps.push_back({gapArea(f, a, b), bottom, top, trim});
    }
}

// A plan ring as a Clipper path, turned left.
Clipper2Lib::PathD pathOf(const std::vector<Vec2>& ring)
{
    return parts::leftPath(ring);
}

// Says whether a plan point lies inside areas given as outlines turning left and holes turning right.
bool insideRings(const std::vector<std::vector<Vec2>>& rings, Vec2 p)
{
    int depth = 0;
    for (const std::vector<Vec2>& ring : rings) {
        if (ring.size() < 3 || !insidePolygon(p, ring)) continue;
        depth += signedArea(ring) > 0.0 ? 1 : -1;
    }
    return depth > 0;
}

// The rings of plan areas, outlines and holes together.
std::vector<std::vector<Vec2>> ringsOf(const std::vector<PlanArea>& areas)
{
    std::vector<std::vector<Vec2>> out;
    for (const PlanArea& a : areas) {
        out.push_back(a.outline);
        for (const std::vector<Vec2>& h : a.holes) out.push_back(h);
    }
    return out;
}

// A jagged round hole on the plan, turning left.
std::vector<Vec2> jaggedBlob(Dice& dice, Vec2 centre, double radius)
{
    const int count = std::clamp(static_cast<int>(std::ceil(2.0 * kPi * radius / 0.25)), 9, 40);
    const double start = dice.between(0.0, 2.0 * kPi);
    std::vector<Vec2> ring;
    for (int k = 0; k < count; ++k) {
        const double angle = start + 2.0 * kPi * (k + dice.between(-0.3, 0.3)) / count;
        const double r = radius * dice.between(0.65, 1.1);
        ring.push_back({centre.x + std::cos(angle) * r, centre.y + std::sin(angle) * r});
    }
    if (signedArea(ring) < 0.0) std::reverse(ring.begin(), ring.end());
    return ring;
}

// A plan disc as a ring of twelve points, turning left.
std::vector<Vec2> disc(Vec2 centre, double radius)
{
    std::vector<Vec2> ring;
    for (int k = 0; k < 12; ++k) {
        const double angle = 2.0 * kPi * k / 12.0;
        ring.push_back({centre.x + std::cos(angle) * radius, centre.y + std::sin(angle) * radius});
    }
    return ring;
}

// The box round some paths: lowest corner, then highest.
std::pair<Vec2, Vec2> boxOf(const Clipper2Lib::PathsD& paths)
{
    Vec2 low{1e300, 1e300};
    Vec2 high{-1e300, -1e300};
    for (const Clipper2Lib::PathD& path : paths) {
        for (const Clipper2Lib::PointD& p : path) {
            low = {std::min(low.x, p.x), std::min(low.y, p.y)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y)};
        }
    }
    return {low, high};
}

// Tries to place a jagged hole of about radius wholly inside allowed. Empty when no try fits.
std::optional<std::vector<Vec2>> placeHole(Dice& dice, const Clipper2Lib::PathsD& allowed, double radius)
{
    if (allowed.empty()) return std::nullopt;
    const std::pair<Vec2, Vec2> box = boxOf(allowed);
    if (box.second.x <= box.first.x || box.second.y <= box.first.y) return std::nullopt;
    for (int attempt = 0; attempt < kTries; ++attempt) {
        const double r = attempt < kTries / 2 ? radius : radius * 0.7;
        const Vec2 centre{dice.between(box.first.x, box.second.x), dice.between(box.first.y, box.second.y)};
        std::vector<Vec2> blob = jaggedBlob(dice, centre, r);
        const Clipper2Lib::PathsD hole{pathOf(blob)};
        const double size = parts::areaOf(hole);
        if (size <= 1e-6) continue;
        if (parts::areaOf(clipped(Clipper2Lib::ClipType::Difference, hole, allowed)) <= 1e-4 * size) return blob;
    }
    return std::nullopt;
}

// A room's floor area as paths. Empty for a room that is not closed.
Clipper2Lib::PathsD roomAreaPaths(const Floor& floor, const Room& room)
{
    Clipper2Lib::PathsD out;
    const RoomShape shape = roomShape(floor, room);
    if (!shape.closed) return out;
    for (const std::vector<Vec2>& ring : shape.floorArea) {
        if (ring.size() < 3) continue;
        Clipper2Lib::PathD path;
        for (const Vec2& p : ring) path.emplace_back(p.x, p.y);
        out.push_back(std::move(path));
    }
    return out;
}

// The footprints a hole keeps clear of on one floor: its stairs and its cores' shafts, grown by kStairClear, and,
// when items is set, its items.
Clipper2Lib::PathsD keepClear(const Plan& plan, std::size_t index, bool items)
{
    Clipper2Lib::PathsD out;
    if (index >= plan.floors.size()) return out;
    const Floor& floor = plan.floors[index];
    for (const Stair& stair : stairsOnFloor(plan, floor)) {
        const StairLayout layout = stairLayout(plan, floor, stair);
        if (layout.status.ok() && layout.footprint.size() >= 3) out.push_back(pathOf(layout.footprint));
    }
    for (const std::vector<Vec2>& shaft : stairCoreShafts(plan, index)) {
        if (shaft.size() >= 3) out.push_back(pathOf(shaft));
    }
    if (!out.empty()) out = offsetByTurning(clipped(Clipper2Lib::ClipType::Union, out, {}), kStairClear);
    if (items) {
        for (const Item& item : floor.items) {
            const double r = std::hypot(item.size.width, item.size.depth) / 2.0 + kItemClear;
            out.push_back(pathOf(disc({item.x, item.y}, r)));
        }
    }
    return out;
}

// The holes in the middle of rooms through the slab between floor index and the one above it, on the plan.
std::vector<std::vector<Vec2>> holesBetween(const Project& project, std::size_t index)
{
    std::vector<std::vector<Vec2>> out;
    const Plan& plan = project.plan;
    if (!plan.ruin || !plan.ruin->roofs || index + 1 >= plan.floors.size()) return out;
    const Ruin& ruin = *plan.ruin;
    const double amount = std::clamp(ruin.amount, kMinRuinAmount, kMaxRuinAmount);
    const Floor& floor = plan.floors[index];
    const Floor& next = plan.floors[index + 1];
    Clipper2Lib::PathsD above;
    for (const Room& room : next.rooms) {
        for (Clipper2Lib::PathD& path : roomAreaPaths(next, room)) above.push_back(std::move(path));
    }
    if (above.empty()) return out;
    const Clipper2Lib::PathsD upper = offsetByTurning(clipped(Clipper2Lib::ClipType::Union, above, {}), -kSlabHoleInset);
    Clipper2Lib::PathsD blocked = keepClear(plan, index, false);
    for (const Clipper2Lib::PathD& path : keepClear(plan, index + 1, true)) blocked.push_back(path);
    for (const Room& room : floor.rooms) {
        Dice dice(ruin, "ruin/" + floor.id + "/" + room.id + "/hole");
        if (dice.unit() >= 0.2 + 0.6 * amount) continue;
        const Clipper2Lib::PathsD own = roomAreaPaths(floor, room);
        if (own.empty()) continue;
        Clipper2Lib::PathsD allowed = clipped(Clipper2Lib::ClipType::Intersection,
                                              offsetByTurning(clipped(Clipper2Lib::ClipType::Union, own, {}), -kSlabHoleInset), upper);
        if (!blocked.empty() && !allowed.empty()) allowed = clipped(Clipper2Lib::ClipType::Difference, allowed, blocked);
        const double radius = (0.4 + 0.9 * amount) * dice.between(0.7, 1.1);
        if (std::optional<std::vector<Vec2>> hole = placeHole(dice, allowed, radius)) {
            blocked.push_back(pathOf(*hole));
            out.push_back(std::move(*hole));
        }
    }
    return out;
}

// One break worked out on the plan, before it is turned into the build's forms.
struct PlannedBreak {
    const WallFrame* frame = nullptr;
    std::vector<Vec2> ring;   // (distance along the wall, world Z), turning left
    double from = 0.0;
    double to = 0.0;
    double drop = 0.0;        // how far it reaches down, metres
    bool top = false;
    std::vector<Vec2> bottom; // a top break's broken edge, sorted by distance
    double low = 0.0;         // a round break's bottom and top, world Z
    double high = 0.0;
};

// A top break from `from` to `to` down from the wall's top: a jagged edge that dips deepest near the middle, from
// just above the top at each end.
PlannedBreak topBreak(Dice& dice, const WallFrame& f, double from, double to, double depth)
{
    PlannedBreak b;
    b.frame = &f;
    b.from = from;
    b.to = to;
    b.drop = depth;
    b.top = true;
    const double top = f.level + f.height;
    const double width = to - from;
    const int count = std::max(3, static_cast<int>(std::ceil(width / kJagStep)));
    const double step = width / count;
    for (int k = 0; k <= count; ++k) {
        double s = from + step * k;
        double z = top + 0.01;
        if (k > 0 && k < count) {
            s += dice.between(-0.3, 0.3) * step;
            const double shape = std::pow(std::sin(kPi * (s - from) / width), 0.6);
            z = std::min(top - 0.02, top - depth * shape * dice.between(0.7, 1.0));
        }
        b.bottom.push_back({s, z});
    }
    b.ring.push_back({to, top + kBuildCutMargin});
    b.ring.push_back({from, top + kBuildCutMargin});
    for (const Vec2& p : b.bottom) b.ring.push_back(p);
    return b;
}

// A round break: an opening's stretch widened to run from `from` to `to`, open from low up to high, with jagged
// sides and head that only ever reach outward.
PlannedBreak roundBreak(Dice& dice, const WallFrame& f, double from, double to, double low, double high)
{
    PlannedBreak b;
    b.frame = &f;
    b.from = from;
    b.to = to;
    b.low = low;
    b.high = high;
    b.drop = high - low;
    b.ring.push_back({from, low});
    b.ring.push_back({to, low});
    const int up = std::max(2, static_cast<int>(std::ceil((high - low) / kJagStep)));
    for (int k = 1; k < up; ++k) b.ring.push_back({to + dice.between(0.0, 0.04), low + (high - low) * k / up});
    const int across = std::max(2, static_cast<int>(std::ceil((to - from) / kJagStep)));
    for (int k = 0; k <= across; ++k) b.ring.push_back({to - (to - from) * k / across, high + dice.between(0.0, 0.04)});
    for (int k = up - 1; k >= 1; --k) b.ring.push_back({from - dice.between(0.0, 0.04), low + (high - low) * k / up});
    return b;
}

// Says whether every point along a stretch of a wall's centre line lies inside the given rings.
bool stretchInside(const WallCurve& curve, double from, double to, const std::vector<std::vector<Vec2>>& rings)
{
    const int count = std::max(2, static_cast<int>(std::ceil((to - from) / 0.25)));
    for (int k = 0; k <= count; ++k) {
        if (!insideRings(rings, pointAlong(curve, from + (to - from) * k / count))) return false;
    }
    return true;
}

// The plan area over a top break that the slab and the roof lose with it: the stretch of the wall, reaching a
// jagged way into the rooms on both sides.
std::vector<Vec2> areaOverBreak(Dice& dice, const WallFrame& f, double from, double to, double reach)
{
    std::vector<Vec2> ring;
    const int count = std::max(2, static_cast<int>(std::ceil((to - from) / 0.15)));
    for (int k = 0; k <= count; ++k) {
        const double s = from + (to - from) * k / count;
        ring.push_back(besideWall(f.curve, s, f.half + reach * dice.between(0.7, 1.1)));
    }
    for (int k = count; k >= 0; --k) {
        const double s = from + (to - from) * k / count;
        ring.push_back(besideWall(f.curve, s, -f.half - reach * dice.between(0.7, 1.1)));
    }
    if (signedArea(ring) < 0.0) std::reverse(ring.begin(), ring.end());
    return ring;
}

// The middle of a ring by its area.
Vec2 centroidOf(const std::vector<Vec2>& ring)
{
    double a = 0.0;
    double cx = 0.0;
    double cy = 0.0;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2 p = ring[i];
        const Vec2 q = ring[(i + 1) % ring.size()];
        const double c = p.x * q.y - q.x * p.y;
        a += c;
        cx += (p.x + q.x) * c;
        cy += (p.y + q.y) * c;
    }
    if (std::fabs(a) < 1e-12) return ring.empty() ? Vec2{} : ring.front();
    return {cx / (3.0 * a), cy / (3.0 * a)};
}

// The round breaks of a floor: each opening the dice pick on a wall that has room for it.
void addRoundBreaks(const Ruin& ruin, const Floor& floor, double level, const std::vector<const Opening*>& built,
                    std::vector<WallFrame>& frames, std::vector<PlannedBreak>& breaks)
{
    const double amount = std::clamp(ruin.amount, kMinRuinAmount, kMaxRuinAmount);
    for (const Opening* opening : built) {
        WallFrame* f = nullptr;
        for (WallFrame& frame : frames) {
            if (frame.wall->id == opening->wall) f = &frame;
        }
        if (!f || opening->corner || opening->height < 0.4) continue;
        Dice dice(ruin, "ruin/" + floor.id + "/" + opening->id + "/round");
        if (dice.unit() >= 0.15 + 0.6 * amount) continue;
        const double a = opening->offset - opening->width / 2.0;
        const double b = opening->offset + opening->width / 2.0;
        double before = dice.between(0.08, 0.15 + 0.45 * amount);
        double after = dice.between(0.08, 0.15 + 0.45 * amount);
        double head = dice.between(0.08, 0.1 + 0.4 * amount);
        // Keep clear of the wall's ends, the walls that meet it and every other opening on it.
        double lowLimit = f->low;
        double highLimit = f->high;
        bool blocked = false;
        for (const Span& s : f->taken) {
            if (s.to <= a) lowLimit = std::max(lowLimit, s.to);
            else if (s.from >= b) highLimit = std::min(highLimit, s.from);
            else blocked = true;
        }
        for (const Opening& other : floor.openings) {
            if (other.id == opening->id || other.wall != opening->wall) continue;
            const double oa = other.offset - other.width / 2.0;
            const double ob = other.offset + other.width / 2.0;
            if (ob <= a) lowLimit = std::max(lowLimit, ob + kOpeningClear);
            else if (oa >= b) highLimit = std::min(highLimit, oa - kOpeningClear);
            else blocked = true;
        }
        before = std::min(before, a - lowLimit - 0.05);
        after = std::min(after, highLimit - 0.05 - b);
        head = std::min(head, f->height - kLintelKeep - 0.05 - (opening->sill + opening->height));
        if (blocked || before < kLeastWiden || after < kLeastWiden || head < kLeastWiden) continue;
        const double low = level + opening->sill + opening->height * dice.between(0.3, 0.6);
        const double high = level + opening->sill + opening->height + head;
        breaks.push_back(roundBreak(dice, *f, a - before, b + after, low, high));
        f->taken.push_back({a - before - 0.1, b + after + 0.1});
    }
}

// The top breaks of a floor, on the walls that stand under its roof sections, with the area over each.
void addTopBreaks(const Ruin& ruin, const Floor& floor, const std::vector<std::vector<Vec2>>& sectionRings,
                  std::vector<WallFrame>& frames, std::vector<PlannedBreak>& breaks,
                  std::vector<std::vector<Vec2>>& overBreaks)
{
    const double amount = std::clamp(ruin.amount, kMinRuinAmount, kMaxRuinAmount);
    for (WallFrame& f : frames) {
        Dice dice(ruin, "ruin/" + floor.id + "/" + f.wall->id + "/top");
        const double length = f.high - f.low;
        const int count = std::min(6, static_cast<int>(std::floor(amount * length / 3.0 + dice.unit())));
        for (int k = 0; k < count; ++k) {
            const double width = std::min((0.6 + 2.0 * amount) * dice.between(0.6, 1.2), length);
            const double depth =
                std::min(f.height * (0.12 + 0.5 * amount) * dice.between(0.7, 1.15), f.height * (1.0 - kStumpShare));
            const double reach = dice.between(0.5, 0.6 + amount);
            for (int attempt = 0; attempt < 6; ++attempt) {
                const double from = dice.between(f.low, std::max(f.low, f.high - width));
                const double to = from + width;
                if (to > f.high + 1e-9 || !clearOf(f.taken, from - 0.15, to + 0.15)) continue;
                if (!stretchInside(f.curve, from, to, sectionRings)) continue;
                breaks.push_back(topBreak(dice, f, from, to, depth));
                f.taken.push_back({from - 0.15, to + 0.15});
                overBreaks.push_back(areaOverBreak(dice, f, from, to, reach));
                break;
            }
        }
    }
}

// Says whether a break reaches an opening's stretch below the opening's head.
bool breakReaches(const PlannedBreak& br, const Opening& opening, double head)
{
    const double a = opening.offset - opening.width / 2.0;
    const double b = opening.offset + opening.width / 2.0;
    if (br.frame->wall->id != opening.wall || br.to <= a || br.from >= b) return false;
    if (!br.top) return true;
    double lowest = std::min(heightOn(br.bottom, std::max(a, br.from)), heightOn(br.bottom, std::min(b, br.to)));
    for (const Vec2& p : br.bottom) {
        if (p.x >= a && p.x <= b) lowest = std::min(lowest, p.y);
    }
    return lowest < head;
}

// Everything worked out for one floor but the roof rims.
RuinFloor layoutFloor(const Project& project, std::size_t index, const std::vector<double>& levels)
{
    RuinFloor out;
    const Plan& plan = project.plan;
    if (!plan.ruin || index >= plan.floors.size() || index >= levels.size()) return out;
    const Ruin& ruin = *plan.ruin;
    const Floor& floor = plan.floors[index];
    const double level = levels[index];
    const double amount = std::clamp(ruin.amount, kMinRuinAmount, kMaxRuinAmount);

    const std::vector<PlanArea> sections = ruin.roofs ? roofSectionAreas(plan, index) : std::vector<PlanArea>{};
    const std::vector<std::vector<Vec2>> sectionRings = ringsOf(sections);
    std::vector<std::vector<Vec2>> roomRings;
    for (const Room& room : floor.rooms) {
        const RoomShape shape = roomShape(floor, room);
        if (!shape.closed) continue;
        for (const std::vector<Vec2>& ring : shape.floorArea) roomRings.push_back(ring);
    }

    std::vector<WallFrame> frames;
    frames.reserve(floor.walls.size());
    for (const Wall& wall : floor.walls) {
        if (std::optional<WallFrame> f = frameOf(floor, wall, level)) frames.push_back(std::move(*f));
    }
    std::vector<const Opening*> built;
    for (const Opening& opening : floor.openings) {
        const Wall* host = findWall(floor, opening.wall);
        if (!host || !isSolidWall(*host) || !checkOpeningFit(floor, opening).ok()) continue;
        built.push_back(&opening);
    }

    std::vector<PlannedBreak> breaks;
    std::vector<std::vector<Vec2>> overBreaks;
    addRoundBreaks(ruin, floor, level, built, frames, breaks);
    if (ruin.roofs && !sectionRings.empty()) addTopBreaks(ruin, floor, sectionRings, frames, breaks, overBreaks);

    // The openings that lose their door or window: glass by chance, and every one a break reaches. A ruined
    // window is open for collision too.
    for (const Opening* opening : built) {
        const double head = level + opening->sill + opening->height;
        bool ruined = false;
        if (ruin.glass) {
            Dice dice(ruin, "ruin/" + floor.id + "/" + opening->id + "/glass");
            ruined = dice.unit() < std::min(1.0, 0.3 + 1.4 * amount);
        }
        for (const PlannedBreak& br : breaks) ruined = ruined || breakReaches(br, *opening, head);
        if (!ruined) continue;
        out.ruinedOpenings.push_back(opening->id);
        if (opening->type != OpeningType::Window) continue;
        const Wall* host = findWall(floor, opening->wall);
        const WallPath path = wallPath(floor, *host);
        if (!path.curve.valid) continue;
        WallFrame plain;
        plain.wall = host;
        plain.curve = path.curve;
        plain.half = host->thickness / 2.0;
        addSpanGaps(plain, opening->offset - opening->width / 2.0, opening->offset + opening->width / 2.0,
                    level + opening->sill, head, false, out.gaps);
    }
    std::sort(out.ruinedOpenings.begin(), out.ruinedOpenings.end());

    for (const PlannedBreak& br : breaks) {
        out.breaks.push_back(breakOf(*br.frame, br.ring));
        if (br.top) addTopGaps(*br.frame, br.bottom, out.gaps);
        else addSpanGaps(*br.frame, br.from, br.to, br.low, br.high, true, out.gaps);
    }

    // Holes through the roof sections and the slab under them, and the areas over the top breaks.
    Clipper2Lib::PathsD open;
    if (ruin.roofs && !sections.empty()) {
        const Clipper2Lib::PathsD clear = keepClear(plan, index, false);
        for (std::size_t k = 0; k < sections.size(); ++k) {
            Dice dice(ruin, "ruin/" + floor.id + "/roof/" + std::to_string(k));
            const double size = planAreaSize(sections[k]);
            const int count = std::min(8, static_cast<int>(std::floor(amount * (1.0 + size / 30.0) + dice.unit())));
            if (count <= 0) continue;
            Clipper2Lib::PathsD allowed = offsetByTurning(parts::pathsOf(std::vector<PlanArea>{sections[k]}), -kRoofHoleInset);
            if (!clear.empty() && !allowed.empty()) allowed = clipped(Clipper2Lib::ClipType::Difference, allowed, clear);
            for (int n = 0; n < count; ++n) {
                const double radius = (0.5 + 1.4 * amount) * dice.between(0.7, 1.2);
                if (std::optional<std::vector<Vec2>> hole = placeHole(dice, allowed, radius)) {
                    const Clipper2Lib::PathD path = pathOf(*hole);
                    open.push_back(path);
                    allowed = clipped(Clipper2Lib::ClipType::Difference, allowed, Clipper2Lib::PathsD{path});
                }
            }
        }
        for (const std::vector<Vec2>& area : overBreaks) open.push_back(pathOf(area));
    }
    std::vector<RingPiece> openPieces;
    if (!open.empty()) {
        openPieces = parts::piecesOf(clipped(Clipper2Lib::ClipType::Union, open, {}));
        const double slabBottom = level + floor.ceilingHeight;
        for (std::size_t k = 0; k < sections.size(); ++k) {
            const Clipper2Lib::PathsD near = offsetByTurning(parts::pathsOf(std::vector<PlanArea>{sections[k]}), 1.0);
            for (const RingPiece& piece : openPieces) {
                if (parts::areaOf(clipped(Clipper2Lib::ClipType::Intersection, parts::pathsOf(piece), near)) <= 1e-6) continue;
                const WorldPolygon world = parts::worldPolygon(piece);
                RoofCut cut;
                cut.floor = floor.id;
                cut.index = static_cast<int>(k);
                cut.cutter = {world.outline, world.holes, slabBottom - 0.01, slabBottom + floor.slabThickness + 100.0,
                              std::string(), std::string()};
                out.roofCuts.push_back(std::move(cut));
            }
        }
    }

    // The slab loses the open holes where no floor stands above, and the holes between floors.
    Clipper2Lib::PathsD slab;
    if (!openPieces.empty()) {
        Clipper2Lib::PathsD pieces;
        for (const RingPiece& piece : openPieces) {
            for (const Clipper2Lib::PathD& path : parts::pathsOf(piece)) pieces.push_back(path);
        }
        const std::vector<PlanArea> exposed = exposedArea(plan, index);
        if (!exposed.empty()) slab = clipped(Clipper2Lib::ClipType::Intersection, pieces, parts::pathsOf(exposed));
    }
    for (const std::vector<Vec2>& hole : holesBetween(project, index)) slab.push_back(pathOf(hole));
    std::vector<RingPiece> slabPieces;
    if (!slab.empty()) slabPieces = parts::piecesOf(clipped(Clipper2Lib::ClipType::Union, slab, {}));
    for (const RingPiece& piece : slabPieces) out.slabHoles.push_back(parts::worldPolygon(piece));

    if (!ruin.rubble) return out;

    // A heap at the foot of each break, on every side that stands on a floor: a room, or the ground beside the
    // floor at ground level.
    const bool onGround = std::fabs(level) < 1e-9;
    for (const PlannedBreak& br : breaks) {
        const WallFrame& f = *br.frame;
        const double middle = (br.from + br.to) / 2.0;
        const double width = br.to - br.from;
        for (const double side : {1.0, -1.0}) {
            const bool inRoom = insideRings(roomRings, besideWall(f.curve, middle, side * (f.half + 0.3)));
            if (!inRoom && !onGround) continue;
            RubbleHeap heap;
            const Vec2 foot = planToWorld(besideWall(f.curve, middle, side * (f.half + 0.01)));
            heap.base = {foot.x, foot.y, level};
            const Vec2 normal = planToWorld(rightOf(tangentAlong(f.curve, middle)));
            heap.facing = {normal.x * side, normal.y * side};
            if (br.top) {
                heap.radius = std::clamp(0.3 * width + 0.25 * br.drop, kHeapLeast, 0.9);
                heap.height = std::clamp(0.15 + 0.25 * br.drop, 0.15, 0.7);
            } else {
                heap.radius = std::clamp(0.25 * width, kHeapLeast, 0.6);
                heap.height = std::clamp(0.1 + 0.1 * br.drop, 0.12, 0.35);
            }
            heap.material = inRoom ? f.wall->materialInside : f.wall->materialOutside;
            out.heaps.push_back(std::move(heap));
        }
    }

    // A heap under each slab hole, where it lands on a room of this floor and not in a hole of this floor's own.
    std::vector<std::vector<Vec2>> below;
    if (index > 0 && !slabPieces.empty()) below = holesBetween(project, index - 1);
    for (const RingPiece& piece : slabPieces) {
        const Vec2 centre = centroidOf(piece.outline);
        if (!insideRings(roomRings, centre)) continue;
        bool overHole = false;
        for (const std::vector<Vec2>& hole : below) overHole = overHole || insidePolygon(centre, hole);
        if (overHole) continue;
        const double size = std::fabs(signedArea(piece.outline));
        RubbleHeap heap;
        const Vec2 foot = planToWorld(centre);
        heap.base = {foot.x, foot.y, level};
        heap.radius = std::clamp(0.6 * std::sqrt(size / kPi), 0.4, 1.0);
        heap.height = 0.25 + 0.35 * amount;
        out.heaps.push_back(std::move(heap));
    }
    return out;
}

// The plane of a face as height over x and y.
struct HeightPlane {
    Vec3 origin;
    double slopeX = 0.0;
    double slopeY = 0.0;

    double at(Vec2 p) const { return origin.z + slopeX * (p.x - origin.x) + slopeY * (p.y - origin.y); }
};

// The height plane of a face. Empty for a face that stands upright or has no area.
std::optional<HeightPlane> heightPlaneOf(const std::vector<Vec3>& ring)
{
    if (ring.size() < 3) return std::nullopt;
    double nx = 0.0;
    double ny = 0.0;
    double nz = 0.0;
    Vec3 mean;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec3& a = ring[i];
        const Vec3& b = ring[(i + 1) % ring.size()];
        nx += (a.y - b.y) * (a.z + b.z);
        ny += (a.z - b.z) * (a.x + b.x);
        nz += (a.x - b.x) * (a.y + b.y);
        mean.x += a.x;
        mean.y += a.y;
        mean.z += a.z;
    }
    const double length = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (length < 1e-12 || std::fabs(nz) <= 1e-6 * length) return std::nullopt;
    const double count = static_cast<double>(ring.size());
    HeightPlane plane;
    plane.origin = {mean.x / count, mean.y / count, mean.z / count};
    plane.slopeX = -nx / nz;
    plane.slopeY = -ny / nz;
    return plane;
}

// A roof face seen from above, for height lookups.
struct FlatFace {
    RoofPart part = RoofPart::Covering;
    HeightPlane plane;
    std::vector<Vec2> outline;
    std::vector<std::vector<Vec2>> holes;

    // Says whether the face covers a point seen from above.
    bool holds(Vec2 p) const
    {
        if (!insidePolygon(p, outline)) return false;
        for (const std::vector<Vec2>& hole : holes) {
            if (insidePolygon(p, hole)) return false;
        }
        return true;
    }
};

// The coverings and undersides of the roofs of one section index, seen from above.
std::vector<FlatFace> flatFaces(const std::vector<RoofBuild>& roofs, int index)
{
    std::vector<FlatFace> out;
    for (const RoofBuild& roof : roofs) {
        if (roof.index != index) continue;
        // A roof with a covering such as thatch has no covering faces, so they are read from its undersides.
        std::vector<RoofFace> seen = roof.faces;
        const bool bare = std::any_of(seen.begin(), seen.end(), [](const RoofFace& f) { return f.part == RoofPart::Covering; });
        if (!bare) {
            for (const RoofFace& face : coveringFacesOf(roof)) seen.push_back(face);
        }
        for (const RoofFace& face : seen) {
            if (face.part != RoofPart::Covering && face.part != RoofPart::Underside) continue;
            const std::optional<HeightPlane> plane = heightPlaneOf(face.outline);
            if (!plane) continue;
            FlatFace flat;
            flat.part = face.part;
            flat.plane = *plane;
            for (const Vec3& p : face.outline) flat.outline.push_back({p.x, p.y});
            for (const std::vector<Vec3>& hole : face.holes) {
                std::vector<Vec2> ring;
                for (const Vec3& p : hole) ring.push_back({p.x, p.y});
                flat.holes.push_back(std::move(ring));
            }
            out.push_back(std::move(flat));
        }
    }
    return out;
}

// One point of a rim: where it is and the roof's underside and covering there.
struct RimSample {
    Vec2 at;
    bool valid = false;
    double low = 0.0;
    double high = 0.0;
};

// The rim heights at a point: the highest covering over it, and the highest underside below that, or
// kRoofThickness under the covering where there is none.
RimSample rimSample(const std::vector<FlatFace>& faces, Vec2 p)
{
    RimSample s;
    s.at = p;
    bool covered = false;
    double cover = 0.0;
    for (const FlatFace& f : faces) {
        if (f.part != RoofPart::Covering || !f.holds(p)) continue;
        cover = covered ? std::max(cover, f.plane.at(p)) : f.plane.at(p);
        covered = true;
    }
    if (!covered) return s;
    bool found = false;
    double under = 0.0;
    for (const FlatFace& f : faces) {
        if (f.part != RoofPart::Underside || !f.holds(p)) continue;
        const double z = f.plane.at(p);
        if (z >= cover - 1e-4) continue;
        under = found ? std::max(under, z) : z;
        found = true;
    }
    s.high = cover;
    s.low = found ? under : cover - kRoofThickness;
    s.valid = s.high - s.low > 1e-3;
    return s;
}

// The faces that close a roof's thickness round a hole: along every ring of the hole, from the underside up to the
// covering, facing into the hole. Nothing where no covering lies over the ring.
std::vector<RoofFace> rimFaces(const WorldPolygon& hole, const std::vector<FlatFace>& faces)
{
    std::vector<RoofFace> out;
    if (faces.empty()) return out;
    std::vector<const std::vector<Vec2>*> rings{&hole.outline};
    for (const std::vector<Vec2>& h : hole.holes) rings.push_back(&h);
    for (const std::vector<Vec2>* ring : rings) {
        std::vector<RimSample> samples;
        for (std::size_t i = 0; i < ring->size(); ++i) {
            const Vec2 a = (*ring)[i];
            const Vec2 b = (*ring)[(i + 1) % ring->size()];
            const int parts = std::max(1, static_cast<int>(std::ceil(std::hypot(b.x - a.x, b.y - a.y) / kRimStep)));
            for (int k = 0; k < parts; ++k) {
                const double t = static_cast<double>(k) / parts;
                samples.push_back(rimSample(faces, {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}));
            }
        }
        for (std::size_t i = 0; i < samples.size(); ++i) {
            const RimSample& a = samples[i];
            const RimSample& b = samples[(i + 1) % samples.size()];
            if (!a.valid || !b.valid || std::hypot(b.at.x - a.at.x, b.at.y - a.at.y) < 1e-6) continue;
            RoofFace face;
            face.part = RoofPart::Edge;
            face.outline = {{a.at.x, a.at.y, a.low}, {a.at.x, a.at.y, a.high}, {b.at.x, b.at.y, b.high}, {b.at.x, b.at.y, b.low}};
            out.push_back(std::move(face));
        }
    }
    return out;
}

// Says whether a world point lies in a gap's area and between its bottom and top, give or take margin.
bool inGap(const RuinGap& gap, const Vec3& p, double margin)
{
    return p.z >= gap.bottom - margin && p.z <= gap.top + margin && insidePolygon({p.x, p.y}, gap.area);
}

// A world ring as a Clipper path.
Clipper2Lib::PathD worldPath(const std::vector<Vec2>& ring)
{
    Clipper2Lib::PathD path;
    for (const Vec2& p : ring) path.emplace_back(p.x, p.y);
    return path;
}

// The convex pieces of what a clip left, each anticlockwise. Empty when it left a ring with a hole, which the caller
// treats as no cut.
std::optional<std::vector<std::vector<Vec2>>> convexOf(const Clipper2Lib::PathsD& paths)
{
    std::vector<std::vector<Vec2>> rings;
    double biggest = 0.0;
    for (const Clipper2Lib::PathD& path : paths) {
        std::vector<Vec2> ring;
        for (const Clipper2Lib::PointD& p : path) ring.push_back({p.x, p.y});
        const double size = signedArea(ring);
        if (std::fabs(size) < 1e-9) continue;
        if (std::fabs(size) > std::fabs(biggest)) biggest = size;
        rings.push_back(std::move(ring));
    }
    std::vector<std::vector<Vec2>> out;
    for (std::vector<Vec2>& ring : rings) {
        const double size = signedArea(ring);
        if ((size > 0.0) != (biggest > 0.0)) return std::nullopt;
        if (size < 0.0) std::reverse(ring.begin(), ring.end());
        WorldPolygon polygon;
        polygon.outline = std::move(ring);
        for (std::vector<Vec2>& piece : convexPieces(polygon)) out.push_back(std::move(piece));
    }
    return out;
}

}

// Checks the values of a ruin.
Status checkRuin(const Ruin& ruin, const std::string& path)
{
    if (!std::isfinite(ruin.amount) || ruin.amount < kMinRuinAmount - 1e-9 || ruin.amount > kMaxRuinAmount + 1e-9) {
        return fail(ErrorCode::InvalidValue, "The ruin amount must be from 0.05 to 1.",
                    path.empty() ? std::string() : path + "/amount");
    }
    return {};
}

// What the ruin takes from one floor, with rims that follow the given roofs.
RuinFloor ruinFloor(const Project& project, std::size_t floorIndex, const std::vector<double>& levels,
                    const std::vector<RoofBuild>& roofs)
{
    RuinFloor out = layoutFloor(project, floorIndex, levels);
    for (const RoofCut& cut : out.roofCuts) {
        WorldPolygon hole;
        hole.outline = cut.cutter.outline;
        hole.holes = cut.cutter.holes;
        out.roofRims.push_back(rimFaces(hole, flatFaces(roofs, cut.index)));
    }
    return out;
}

// What the ruin takes from one floor, working out its roofs.
RuinFloor ruinFloor(const Project& project, std::size_t floorIndex, const std::vector<double>& levels)
{
    const Plan& plan = project.plan;
    if (!plan.ruin || floorIndex >= plan.floors.size()) return {};
    if (!plan.ruin->roofs) return ruinFloor(project, floorIndex, levels, std::vector<RoofBuild>{});
    return ruinFloor(project, floorIndex, levels, floorRoofs(plan, floorIndex, levels).roofs);
}

// The project to build: the plan as it is.
Project withRuins(const Project& project)
{
    return project;
}

// Cuts every hole first, then adds the rims, so no cut reaches a rim.
void applyRuinToRoofs(std::vector<RoofBuild>& roofs, const RuinFloor& ruin)
{
    for (const RoofCut& cut : ruin.roofCuts) {
        for (RoofBuild& roof : roofs) {
            if (roof.index == cut.index) cutRoofFaces(roof.faces, cut.cutter);
        }
    }
    for (std::size_t i = 0; i < ruin.roofCuts.size() && i < ruin.roofRims.size(); ++i) {
        for (RoofBuild& roof : roofs) {
            if (roof.index != ruin.roofCuts[i].index) continue;
            roof.faces.insert(roof.faces.end(), ruin.roofRims[i].begin(), ruin.roofRims[i].end());
            break;
        }
    }
}

// Leaves out the sweeps that run through a gap.
void dropRuinedTrim(std::vector<TrimBuild>& trim, const std::vector<RuinGap>& gaps)
{
    if (gaps.empty()) return;
    for (TrimBuild& kind : trim) {
        std::erase_if(kind.sweeps, [&gaps](const Sweep& sweep) {
            for (const std::vector<Vec3>& section : sweep.sections) {
                for (const Vec3& p : section) {
                    for (const RuinGap& gap : gaps) {
                        if (gap.trim && inGap(gap, p, 0.02)) return true;
                    }
                }
            }
            return false;
        });
    }
    std::erase_if(trim, [](const TrimBuild& kind) { return kind.sweeps.empty(); });
}

// Opens the gaps in the wall collision.
void cutRuinCollision(std::vector<CollisionShape>& shapes, const std::vector<RuinGap>& gaps)
{
    if (gaps.empty()) return;
    for (CollisionShape& shape : shapes) {
        if (shape.kind != CollisionTargetKind::Walls) continue;
        std::vector<CollisionPiece> pieces = std::move(shape.pieces);
        for (const RuinGap& gap : gaps) {
            const Clipper2Lib::PathsD area{worldPath(gap.area)};
            std::vector<CollisionPiece> next;
            for (CollisionPiece& piece : pieces) {
                if (piece.top <= gap.bottom + 1e-6 || piece.bottom >= gap.top - 1e-6) {
                    next.push_back(std::move(piece));
                    continue;
                }
                const Clipper2Lib::PathsD subject{worldPath(piece.outline)};
                const Clipper2Lib::PathsD inside = Clipper2Lib::Intersect(subject, area, Clipper2Lib::FillRule::NonZero, 8);
                if (std::fabs(Clipper2Lib::Area(inside)) < 1e-9) {
                    next.push_back(std::move(piece));
                    continue;
                }
                const Clipper2Lib::PathsD outside = Clipper2Lib::Difference(subject, area, Clipper2Lib::FillRule::NonZero, 8);
                const std::optional<std::vector<std::vector<Vec2>>> kept = convexOf(outside);
                const std::optional<std::vector<std::vector<Vec2>>> cut = convexOf(inside);
                if (!kept || !cut) {
                    next.push_back(std::move(piece));
                    continue;
                }
                for (const std::vector<Vec2>& ring : *kept) next.push_back({ring, piece.bottom, piece.top});
                for (const std::vector<Vec2>& ring : *cut) {
                    if (gap.bottom > piece.bottom + 1e-6) next.push_back({ring, piece.bottom, std::min(gap.bottom, piece.top)});
                    if (gap.top < piece.top - 1e-6) next.push_back({ring, std::max(gap.top, piece.bottom), piece.top});
                }
            }
            pieces = std::move(next);
        }
        shape.pieces = std::move(pieces);
    }
    std::erase_if(shapes, [](const CollisionShape& shape) { return shape.pieces.empty() && shape.hulls.empty(); });
}

}

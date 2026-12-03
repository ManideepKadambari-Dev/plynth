#include "plynth/core/StairCores.h"

#include "plynth/core/Geometry.h"

#include "ClipperInclude.h"
#include "parts/DeckShape.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace plynth {

namespace {

// Says whether a number is finite and from low to high, allowing for rounding.
bool inRange(double v, double low, double high)
{
    return std::isfinite(v) && v >= low - 1e-9 && v <= high + 1e-9;
}

// Says whether text is a catalog name: letters, digits, "_" and "-", at most 128 characters.
bool wellFormedName(const std::string& name)
{
    if (name.empty() || name.size() > 128) return false;
    for (char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

// The plan points of an outline.
std::vector<Vec2> pointsOf(const std::vector<PlanXY>& outline)
{
    std::vector<Vec2> out;
    for (const PlanXY& p : outline) out.push_back({p.x, p.y});
    return out;
}

// The length of one outline edge.
double edgeLength(const std::vector<PlanXY>& outline, std::size_t edge)
{
    const PlanXY& a = outline[edge];
    const PlanXY& b = outline[(edge + 1) % outline.size()];
    return std::hypot(b.x - a.x, b.y - a.y);
}

// A refusal with where made from path and a field name, or without one when path is empty.
Status refuse(const std::string& message, const std::string& path, const char* field)
{
    return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + "/" + field);
}

// Whether the core's outline can be built: a simple polygon.
bool buildable(const StairCore& core)
{
    return deckshape::simpleOutline(pointsOf(core.outline));
}

// Whether a lift also cuts the slab above the floor at floorIndex: the one under its lowest floor when it has a pit,
// and the one above its highest floor when it has an overrun.
bool liftCuts(const StairCore& core, std::pair<std::size_t, std::size_t> range, std::size_t floorIndex)
{
    if (core.kind != CoreKind::Lift) return false;
    if (core.pitDepth > 0.0 && range.first > 0 && floorIndex == range.first - 1) return true;
    return core.overrun > 0.0 && floorIndex == range.second;
}

// A plan ring as a world ring: y turned into -y, points reversed so it stays anticlockwise when it was.
std::vector<Vec2> worldRing(const std::vector<Vec2>& plan)
{
    std::vector<Vec2> out;
    for (auto it = plan.rbegin(); it != plan.rend(); ++it) out.push_back({it->x, -it->y});
    return out;
}

}

// Checks the values of a core.
Status checkStairCoreValues(const StairCore& core, const std::string& path)
{
    for (const PlanXY& p : core.outline) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
            return refuse("The stair core outline points must be finite numbers.", path, "outline");
        }
    }
    if (core.outline.size() < 3) return refuse("A stair core outline needs at least three points.", path, "outline");
    double twice = 0.0;
    for (std::size_t i = 0; i < core.outline.size(); ++i) {
        const PlanXY& a = core.outline[i];
        const PlanXY& b = core.outline[(i + 1) % core.outline.size()];
        twice += a.x * b.y - b.x * a.y;
    }
    if (!(std::fabs(twice) / 2.0 > 0.01)) {
        return refuse("The stair core outline must enclose more than 0.01 square metres.", path, "outline");
    }
    if (!inRange(core.thickness, kMinCoreThickness, kMaxCoreThickness)) {
        return refuse("The stair core wall thickness must be from 0.05 to 1 metre.", path, "thickness");
    }
    if (!inRange(core.doorWidth, kMinCoreDoorWidth, kMaxCoreDoorWidth)) {
        return refuse("The stair core door width must be from 0.5 to 3 metres.", path, "door_width");
    }
    if (!inRange(core.doorHeight, kMinCoreDoorHeight, kMaxCoreDoorHeight)) {
        return refuse("The stair core door height must be from 1.5 to 4 metres.", path, "door_height");
    }
    if (core.doorEdge < 0 || static_cast<std::size_t>(core.doorEdge) >= core.outline.size()) {
        return refuse("The stair core door edge must be an edge of the outline, from 0 to " + std::to_string(core.outline.size() - 1) + ".",
                      path, "door_edge");
    }
    if (core.fromFloor.empty() || core.toFloor.empty()) return refuse("A stair core needs a lowest and a highest floor.", path, "from_floor");
    if (core.material && !wellFormedName(*core.material)) {
        return refuse("The stair core material \"" + *core.material + "\" is not a valid name.", path, "material");
    }
    if (!inRange(core.pitDepth, 0.0, kMaxPitDepth)) return refuse("The lift pit depth must be from 0 to 3 metres.", path, "pit_depth");
    if (!inRange(core.overrun, 0.0, kMaxOverrun)) return refuse("The lift overrun must be from 0 to 6 metres.", path, "overrun");
    return {};
}

Status checkStairCore(const StairCore& core)
{
    if (const Status s = checkStairCoreValues(core, {}); !s.ok()) return s;
    const double room = core.doorWidth + core.thickness + 2.0 * kCoreDoorMargin;
    if (edgeLength(core.outline, static_cast<std::size_t>(core.doorEdge)) < room - 1e-9) {
        return refuse("The edge of the stair core door is too short for the door. It needs at least " + std::to_string(room).substr(0, 4)
                          + " metres.",
                      {}, "door_edge");
    }
    return {};
}

// Finds the edge of an outline that lies furthest toward a side.
std::optional<int> doorEdgeForSide(const std::vector<PlanXY>& outline, std::string_view side)
{
    if (outline.size() < 3) return std::nullopt;
    Vec2 way;
    if (side == "north") way = {0.0, -1.0};
    else if (side == "south") way = {0.0, 1.0};
    else if (side == "east") way = {1.0, 0.0};
    else if (side == "west") way = {-1.0, 0.0};
    else return std::nullopt;
    int best = 0;
    double bestScore = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const PlanXY& a = outline[i];
        const PlanXY& b = outline[(i + 1) % outline.size()];
        const double score = ((a.x + b.x) / 2.0) * way.x + ((a.y + b.y) / 2.0) * way.y;
        if (score > bestScore + 1e-9) {
            bestScore = score;
            best = static_cast<int>(i);
        }
    }
    return best;
}

std::vector<PlanXY> rectangleOutline(double x, double y, double width, double depth)
{
    return {{x, y}, {x + width, y}, {x + width, y + depth}, {x, y + depth}};
}

// Finds the floors of the range in plan order.
std::optional<std::pair<std::size_t, std::size_t>> stairCoreRange(const Plan& plan, const StairCore& core)
{
    const std::optional<std::size_t> from = floorIndex(plan, core.fromFloor);
    const std::optional<std::size_t> to = floorIndex(plan, core.toFloor);
    if (!from || !to || *from > *to) return std::nullopt;
    return std::make_pair(*from, *to);
}

// Finds the problems of the cores of a plan.
std::vector<StairCoreProblem> stairCoreProblems(const Plan& plan)
{
    std::vector<StairCoreProblem> out;
    for (const StairCore& core : plan.stairCores) {
        if (!stairCoreRange(plan, core)) {
            out.push_back({core.id, "stair_core_floor_missing", false,
                           "Stair core " + core.id + " names floors that are not in the plan or are in the wrong order, so it is left out."});
            continue;
        }
        if (!buildable(core)) {
            out.push_back({core.id, "stair_core_outline_invalid", true,
                           "Stair core " + core.id + " has an outline that crosses itself or has no area, so it is left out."});
        }
    }
    return out;
}

// Pushes the outline in by half the wall thickness.
std::vector<Vec2> stairCoreShaft(const StairCore& core)
{
    const std::vector<Vec2> outline = pointsOf(core.outline);
    if (outline.size() < 3) return {};
    Clipper2Lib::PathD path;
    for (const Vec2& p : outline) path.emplace_back(p.x, p.y);
    const Clipper2Lib::PathsD result = Clipper2Lib::InflatePaths(Clipper2Lib::PathsD{path}, -core.thickness / 2.0,
                                                                 Clipper2Lib::JoinType::Miter, Clipper2Lib::EndType::Polygon, 10.0, 6);
    std::vector<Vec2> best;
    double bestArea = 0.0;
    for (const Clipper2Lib::PathD& piece : result) {
        std::vector<Vec2> points;
        for (const Clipper2Lib::PointD& p : piece) points.push_back({p.x, p.y});
        const double area = std::fabs(signedArea(points));
        if (points.size() >= 3 && area > bestArea) {
            bestArea = area;
            best = std::move(points);
        }
    }
    return best;
}

// Finds the shafts through the slab above a floor.
std::vector<std::vector<Vec2>> stairCoreShafts(const Plan& plan, std::size_t floorIndex)
{
    std::vector<std::vector<Vec2>> out;
    for (const StairCore& core : plan.stairCores) {
        const auto range = stairCoreRange(plan, core);
        if (!range || !buildable(core)) continue;
        if (!(floorIndex >= range->first && floorIndex < range->second) && !liftCuts(core, *range, floorIndex)) continue;
        std::vector<Vec2> shaft = stairCoreShaft(core);
        if (shaft.size() >= 3) out.push_back(std::move(shaft));
    }
    return out;
}

std::vector<WorldPolygon> stairCoreShaftHoles(const Plan& plan, std::size_t floorIndex)
{
    std::vector<WorldPolygon> out;
    for (std::vector<Vec2>& ring : stairCoreShafts(plan, floorIndex)) {
        WorldPolygon polygon;
        polygon.outline = worldRing(ring);
        if (signedArea(polygon.outline) < 0.0) std::reverse(polygon.outline.begin(), polygon.outline.end());
        out.push_back(std::move(polygon));
    }
    return out;
}

// Adds a core's walls, door and rooms to the floors of its range.
Project withStairCores(const Project& project)
{
    Project out = project;
    for (const StairCore& core : project.plan.stairCores) {
        const auto range = stairCoreRange(project.plan, core);
        if (!range || !buildable(core) || !checkStairCoreValues(core, {}).ok()) continue;
        const std::vector<Vec2> ring = pointsOf(core.outline);
        const std::size_t n = ring.size();
        for (std::size_t fi = range->first; fi <= range->second; ++fi) {
            Floor& floor = out.plan.floors[fi];
            const std::string stem = core.id + "_" + floor.id;
            Room room;
            room.id = stem + "_r";
            room.dressing = false;
            for (std::size_t i = 0; i < n; ++i) {
                Point point;
                point.id = stem + "_p" + std::to_string(i);
                point.x = ring[i].x;
                point.y = ring[i].y;
                floor.points.push_back(std::move(point));
            }
            for (std::size_t i = 0; i < n; ++i) {
                Wall wall;
                wall.id = stem + "_w" + std::to_string(i);
                wall.from = stem + "_p" + std::to_string(i);
                wall.to = stem + "_p" + std::to_string((i + 1) % n);
                wall.thickness = core.thickness;
                wall.materialInside = core.material;
                wall.materialOutside = core.material;
                room.walls.push_back(wall.id);
                floor.walls.push_back(std::move(wall));
            }
            const std::size_t edge = static_cast<std::size_t>(core.doorEdge);
            Opening door;
            door.id = stem + "_d";
            door.wall = stem + "_w" + std::to_string(edge);
            door.type = OpeningType::Door;
            door.offset = distance(ring[edge], ring[(edge + 1) % n]) / 2.0;
            door.width = core.doorWidth;
            door.height = core.doorHeight;
            // The door swings outward, to the side of the wall that is not inside the outline.
            {
                const Vec2 a = ring[edge];
                const Vec2 b = ring[(edge + 1) % n];
                const double length = distance(a, b);
                const Vec2 right = rightOf({(b.x - a.x) / length, (b.y - a.y) / length});
                const Vec2 probe{(a.x + b.x) / 2.0 + right.x * 0.1, (a.y + b.y) / 2.0 + right.y * 0.1};
                door.swing = insidePolygon(probe, ring) ? WallSide::Left : WallSide::Right;
            }
            // A lift's door is a plain opening: the lift_shafts part maker builds the door in it.
            if (core.kind == CoreKind::Lift) door.type = OpeningType::Plain;
            floor.openings.push_back(std::move(door));
            // A lift has no rooms: its pit and overrun stay open to the shaft.
            if (core.kind != CoreKind::Lift && (fi == range->first || fi == range->second)) floor.rooms.push_back(std::move(room));
        }
    }
    return out;
}

}

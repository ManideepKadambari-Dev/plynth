#include "plynth/core/WallCap.h"

#include "plynth/core/DoubleHeight.h"
#include "plynth/core/Geometry.h"
#include "plynth/core/Storeys.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <utility>

namespace plynth {

namespace {

constexpr double kEndClearance = 0.05; // points this near a wall's ends are not tested: they touch the walls it meets
constexpr double kSampleStep = 0.1;    // the centre line is tested at this spacing

// A length in metres for a message, such as "3.40 m".
std::string metres(double value)
{
    char text[32];
    std::snprintf(text, sizeof text, "%.2f m", value);
    return text;
}

// Says whether a plan point lies in a footprint piece and in none of its holes.
bool inArea(Vec2 p, const PlanArea& area)
{
    if (area.outline.size() < 3 || !insidePolygon(p, area.outline)) return false;
    return std::none_of(area.holes.begin(), area.holes.end(),
                        [&](const std::vector<Vec2>& hole) { return hole.size() >= 3 && insidePolygon(p, hole); });
}

// Says whether a plan point lies in one of a floor's voids.
bool inVoid(Vec2 p, const Floor& floor)
{
    for (const FloorVoid& v : floor.voids) {
        std::vector<Vec2> ring;
        for (const PlanXY& q : v.outline) ring.push_back({q.x, q.y});
        if (ring.size() >= 3 && insidePolygon(p, ring)) return true;
    }
    return false;
}

// Says whether the floor above covers some of a wall's centre line, away from its ends.
bool covered(const Floor& floor, const Wall& wall, const Floor& above, const std::vector<PlanArea>& footprint)
{
    const std::vector<Vec2> line = wallPath(floor, wall).centreLine;
    double total = 0.0;
    for (std::size_t i = 1; i < line.size(); ++i) total += distance(line[i - 1], line[i]);
    if (total <= 2.0 * kEndClearance) return false;
    double walked = 0.0;
    for (std::size_t i = 1; i < line.size(); ++i) {
        const double length = distance(line[i - 1], line[i]);
        if (length <= 0.0) continue;
        for (double t = 0.0; t <= length + 1e-9; t += kSampleStep) {
            const double along = walked + t;
            if (along < kEndClearance || along > total - kEndClearance) continue;
            const double s = std::min(t, length) / length;
            const Vec2 p{line[i - 1].x + (line[i].x - line[i - 1].x) * s, line[i - 1].y + (line[i].y - line[i - 1].y) * s};
            if (inVoid(p, above)) continue;
            if (std::any_of(footprint.begin(), footprint.end(), [&](const PlanArea& a) { return inArea(p, a); })) return true;
        }
        walked += length;
    }
    return false;
}

}

std::vector<CappedWall> cappedWalls(const Plan& plan)
{
    std::set<std::pair<Id, Id>> doubleHeight;
    for (const DoubleHeightRoom& d : doubleHeightRooms(plan)) {
        for (const Floor& floor : plan.floors) {
            if (floor.id != d.floor) continue;
            for (const Room& room : floor.rooms) {
                if (room.id != d.room) continue;
                for (const Id& wall : room.walls) doubleHeight.insert({floor.id, wall});
            }
        }
        for (const Id& wall : d.raisedWalls) doubleHeight.insert({d.floor, wall});
    }
    std::vector<CappedWall> out;
    for (std::size_t i = 0; i + 1 < plan.floors.size(); ++i) {
        const Floor& floor = plan.floors[i];
        const Floor& above = plan.floors[i + 1];
        std::optional<std::vector<PlanArea>> footprint;
        for (const Wall& wall : floor.walls) {
            if (!wall.height || *wall.height <= floor.ceilingHeight + 1e-9) continue;
            if (doubleHeight.count({floor.id, wall.id})) continue;
            if (!footprint) footprint = floorFootprint(above);
            if (!covered(floor, wall, above, *footprint)) continue;
            out.push_back({floor.id, wall.id, *wall.height, floor.ceilingHeight});
        }
    }
    return out;
}

std::optional<Plan> withCappedWalls(const Plan& plan)
{
    const std::vector<CappedWall> capped = cappedWalls(plan);
    if (capped.empty()) return std::nullopt;
    Plan out = plan;
    for (const CappedWall& c : capped) {
        for (Floor& floor : out.floors) {
            if (floor.id != c.floor) continue;
            for (Wall& wall : floor.walls) {
                if (wall.id == c.wall) wall.height = c.built;
            }
        }
    }
    return out;
}

std::vector<BuildProblem> cappedWallProblems(const Plan& plan)
{
    std::vector<BuildProblem> problems;
    for (const CappedWall& c : cappedWalls(plan)) {
        std::string name = c.floor;
        for (const Floor& floor : plan.floors) {
            if (floor.id == c.floor) name = floor.name;
        }
        BuildProblem p;
        p.code = "wall_above_storey";
        p.severity = BuildSeverity::Warning;
        p.message = "Wall " + c.wall + " on " + name + " is set to " + metres(c.asked) +
                    ", but the floor above stands over it, so it is built " + metres(c.built) +
                    " high, up to the slab. Lower it, or make its room double height.";
        p.floor = c.floor;
        p.object = c.wall;
        p.step = std::string(kCheckStep);
        problems.push_back(std::move(p));
    }
    return problems;
}

}

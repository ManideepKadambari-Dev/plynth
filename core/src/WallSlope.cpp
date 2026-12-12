#include "plynth/core/WallSlope.h"

#include "plynth/core/Columns.h"
#include "plynth/core/SplitLevels.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

namespace plynth {

namespace {

// Corners where two faces meet at less than about 3 degrees are treated as running on, not as a corner.
constexpr double kParallel = 0.05;

// A corner never moves further than this many times the largest face move beside it, however sharp the corner.
constexpr double kMostReach = 4.0;

// The tangent of the lean angle of a wall.
double leanTan(const WallSlope& slope)
{
    return std::tan(slope.lean * std::numbers::pi / 180.0);
}

// The unit direction of a ring edge and the outward normal (to its right, seen from above).
struct EdgeLine {
    Vec2 normal;
    double move = 0.0; // outward, metres per metre of height
    bool valid = false;
};

}

// The slope a wall is built with.
WallSlope wallSlope(const Wall& wall)
{
    WallSlope slope;
    slope.lean = wall.lean;
    slope.batter = wall.batter;
    if (slope.batter > 0.0) {
        const double most = std::max(0.0, (wall.thickness - kMinWallTopThickness) / 2.0);
        if (slope.batter > most) {
            slope.batter = most;
            slope.clamped = true;
        }
    }
    return slope;
}

// How far a face moves outward for each metre of height.
double faceOutwardPerMetre(const WallSlope& slope, std::optional<WallSide> side, double wallHeight)
{
    if (!side) return 0.0;
    const double lean = leanTan(slope) * (*side == WallSide::Right ? 1.0 : -1.0);
    const double batter = wallHeight > 1e-9 ? slope.batter / wallHeight : 0.0;
    return lean - batter;
}

// Works out the slope of every corner of every ring.
void applyWallSlopes(const Floor& floor, std::vector<WallSolid>& solids)
{
    if (!floorHasSlopedWalls(floor)) return;
    std::map<Id, std::pair<WallSlope, double>> byWall;
    for (const Wall& wall : floor.walls) {
        const WallSlope slope = wallSlope(wall);
        if (slope.sloped()) byWall[wall.id] = {slope, wallHeight(floor, wall)};
    }

    const auto apply = [&](WallRing& ring) {
        const std::size_t n = ring.points.size();
        if (n < 3 || ring.edges.size() != n) return;
        std::vector<EdgeLine> lines(n);
        double most = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const Vec2 a = ring.points[i];
            const Vec2 b = ring.points[(i + 1) % n];
            const double length = std::hypot(b.x - a.x, b.y - a.y);
            if (length < 1e-9) continue;
            lines[i].normal = {(b.y - a.y) / length, -(b.x - a.x) / length};
            lines[i].valid = true;
            const WallEdge& edge = ring.edges[i];
            const auto found = byWall.find(edge.wall);
            if (found == byWall.end()) continue;
            lines[i].move = faceOutwardPerMetre(found->second.first, edge.side, found->second.second);
            most = std::max(most, std::fabs(lines[i].move));
        }
        if (most <= 0.0) return;

        std::vector<Vec2> slope(n);
        bool any = false;
        for (std::size_t i = 0; i < n; ++i) {
            const EdgeLine& before = lines[(i + n - 1) % n];
            const EdgeLine& after = lines[i];
            if (!before.valid || !after.valid) continue;
            const double det = before.normal.x * after.normal.y - before.normal.y * after.normal.x;
            Vec2 move;
            if (std::fabs(det) < kParallel) {
                const double average = (before.move + after.move) / 2.0;
                move = {after.normal.x * average, after.normal.y * average};
            } else {
                move = {(before.move * after.normal.y - after.move * before.normal.y) / det,
                        (before.normal.x * after.move - after.normal.x * before.move) / det};
                const double size = std::hypot(move.x, move.y);
                const double limit = kMostReach * std::max(std::fabs(before.move), std::fabs(after.move));
                if (size > limit && size > 0.0) move = {move.x * limit / size, move.y * limit / size};
            }
            slope[i] = move;
            any = any || move.x != 0.0 || move.y != 0.0;
        }
        if (any) ring.slope = std::move(slope);
    };

    for (WallSolid& solid : solids) {
        apply(solid.outline);
        for (WallRing& hole : solid.holes) apply(hole);
    }
}

// The sideways move per metre at a position on a ring.
Vec2 slopeAt(const std::vector<WallSolid>& solids, Vec2 position)
{
    double best = kSlopeReach;
    Vec2 found;
    const auto look = [&](const WallRing& ring) {
        const std::size_t n = ring.points.size();
        if (ring.slope.size() != n) return;
        for (std::size_t i = 0; i < n; ++i) {
            const Vec2 a = ring.points[i];
            const Vec2 b = ring.points[(i + 1) % n];
            const SegmentProjection hit = projectOntoSegment(position, a, b);
            if (hit.distance >= best) continue;
            best = hit.distance;
            const double length = std::hypot(b.x - a.x, b.y - a.y);
            const double k = length > 1e-12 ? hit.offset / length : 0.0;
            const Vec2 sa = ring.slope[i];
            const Vec2 sb = ring.slope[(i + 1) % n];
            found = {sa.x + (sb.x - sa.x) * k, sa.y + (sb.y - sa.y) * k};
        }
    };
    for (const WallSolid& solid : solids) {
        look(solid.outline);
        for (const WallRing& hole : solid.holes) look(hole);
    }
    return found;
}

// The problems of the sloped walls of a floor.
std::vector<BuildProblem> slopedWallProblems(const Floor& floor)
{
    std::vector<BuildProblem> out;
    const auto add = [&](const char* code, std::string message, const Id& object) {
        BuildProblem problem;
        problem.code = code;
        problem.severity = BuildSeverity::Warning;
        problem.message = std::move(message);
        problem.floor = floor.id;
        problem.object = object;
        problem.step = std::string(kCheckStep);
        out.push_back(std::move(problem));
    };
    for (const Wall& wall : floor.walls) {
        if (!isSolidWall(wall) || wall.batter <= 0.0) continue;
        if (wallSlope(wall).clamped) {
            add("wall_top_too_thin",
                "Wall " + wall.id + " is too thin for its batter, so its top is kept " +
                    std::to_string(kMinWallTopThickness).substr(0, 4) + " m thick. Use a smaller batter or a thicker wall.",
                wall.id);
        }
    }
    for (const Opening& opening : floor.openings) {
        if (!opening.depth || *opening.depth == 0.0) continue;
        const Wall* wall = findWall(floor, opening.wall);
        if (!wall || !isSolidWall(*wall) || wall->batter == 0.0) continue;
        const double half = thicknessAt(floor, *wall, openingLevel(floor, opening).base() + opening.sill + opening.height) / 2.0;
        if (std::fabs(*opening.depth) > half) {
            add("opening_outside_sloped_wall",
                "Opening " + opening.id + " is set so far across wall " + wall->id +
                    " that it leaves the wall at the top of the opening. Move it back toward the middle of the wall.",
                opening.id);
        }
    }
    return out;
}

// Moves a room's ceiling to the tops of the walls.
void followWallTops(RoomBuild& room, const std::vector<WallSolid>& solids, double height)
{
    const auto move = [&](std::vector<Vec2>& ring) {
        for (Vec2& p : ring) {
            const Vec2 slope = slopeAt(solids, p);
            p = {p.x + slope.x * height, p.y + slope.y * height};
        }
    };
    for (WorldPolygon& polygon : room.ceilingPolygons) {
        move(polygon.outline);
        for (std::vector<Vec2>& hole : polygon.holes) move(hole);
    }
}

// Whether a floor has a sloped solid wall.
bool floorHasSlopedWalls(const Floor& floor)
{
    for (const Wall& wall : floor.walls) {
        if ((wall.lean != 0.0 || wall.batter != 0.0) && isSolidWall(wall)) return true;
    }
    return false;
}

// How far a wall's centre line has moved toward its right side at a height.
double leanShiftAt(const Wall& wall, double height)
{
    if (wall.lean == 0.0) return 0.0;
    return std::tan(wall.lean * std::numbers::pi / 180.0) * height;
}

// The thickness of a wall at a height.
double thicknessAt(const Floor& floor, const Wall& wall, double height)
{
    const WallSlope slope = wallSlope(wall);
    const double top = wallHeight(floor, wall);
    if (slope.batter == 0.0 || top < 1e-9) return wall.thickness;
    return wall.thickness - 2.0 * slope.batter * std::min(height, top) / top;
}

// How far a wall's face lies from its centre line at a height.
double faceOffsetAt(const Floor& floor, const Wall& wall, double side, double height)
{
    return leanShiftAt(wall, height) + side * thicknessAt(floor, wall, height) / 2.0;
}

}

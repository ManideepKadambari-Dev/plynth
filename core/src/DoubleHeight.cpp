#include "plynth/core/DoubleHeight.h"

#include "plynth/core/Railings.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/SplitLevels.h"
#include "plynth/core/WallGeometry.h"

#include "ClipperInclude.h"
#include "parts/PartRings.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <utility>

namespace plynth {

namespace {

constexpr double kMinOpeningArea = 0.05;   // square metres of a room outline worth an opening
constexpr double kOverlapArea = 0.05;      // square metres of an upper room over the opening that is reported
constexpr double kWallOverlapArea = 0.02;  // square metres of an upper wall over the opening that is reported
constexpr double kMinUpperWall = 2.0;      // the lowest an upper wall may be and still continue a raised wall
constexpr int kSamples = 5;                // places along a wall that must lie under an upper wall

// A warning of the check step.
BuildProblem warning(std::string code, std::string message, const Id& floor, const Id& object)
{
    BuildProblem p;
    p.code = std::move(code);
    p.severity = BuildSeverity::Warning;
    p.message = std::move(message);
    p.floor = floor;
    p.object = object;
    p.step = std::string(kCheckStep);
    return p;
}

// Says whether a position is inside a ring, by counting the edges a ray to the right crosses.
bool inside(Vec2 p, const std::vector<Vec2>& ring)
{
    bool in = false;
    const std::size_t n = ring.size();
    for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
        const Vec2 a = ring[i];
        const Vec2 b = ring[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

// The outline of the floor area of a room that goes round most of it: the outer ring with the biggest area. Empty when
// the room is not closed or has none.
std::vector<Vec2> largestOuter(const RoomShape& shape)
{
    std::vector<Vec2> best;
    double bestArea = 0.0;
    if (!shape.closed) return best;
    for (const std::vector<Vec2>& ring : shape.floorArea) {
        const double area = signedArea(ring);
        if (area > bestArea) {
            best = ring;
            bestArea = area;
        }
    }
    return best;
}

// The railing height a style can be built at, as near the usual metre as it allows.
double railingHeightFor(const std::string& styleId)
{
    const double usual = 1.0;
    if (const RailingStyle* style = findRailingStyle(styleId)) return std::clamp(usual, style->minHeight(), style->maxHeight());
    return usual;
}

// Whether a wall of a room is shared with another room of the floor whose ceiling is not raised. Above that room is the slab
// of the floor above, so the wall stays at the storey and the slab edge and the rail stand on top of it.
bool sharedWithLowRoom(const Floor& floor, const Room& room, const Id& wallId)
{
    for (const Room& other : floor.rooms) {
        if (other.id == room.id) continue;
        if (std::find(other.walls.begin(), other.walls.end(), wallId) == other.walls.end()) continue;
        if (roomLevel(floor, other).ceiling <= floor.ceilingHeight + 1e-9) return true;
    }
    return false;
}

// The bands of the solid walls of a floor that can continue a wall below, as Clipper paths.
Clipper2Lib::PathsD continuingBands(const Floor& upper)
{
    Clipper2Lib::PathsD bands;
    for (const Wall& wall : upper.walls) {
        if (wall.kind != WallKind::Solid) continue;
        if (wall.height && *wall.height < kMinUpperWall) continue;
        for (const std::vector<Vec2>& band : wallOutline(upper, wall)) bands.push_back(parts::leftPath(band));
    }
    return bands;
}

// Whether a wall is covered along its whole length by the walls of the floor above, at a few places along it.
bool coveredAbove(const Floor& floor, const Wall& wall, const Clipper2Lib::PathsD& bands)
{
    if (bands.empty()) return false;
    const WallCurve curve = wallCurve(floor, wall);
    if (!curve.valid || !(curve.length > 1e-9)) return false;
    for (int k = 0; k < kSamples; ++k) {
        const double at = curve.length * (0.1 + 0.8 * static_cast<double>(k) / static_cast<double>(kSamples - 1));
        const Vec2 p = pointAlong(curve, at);
        bool covered = false;
        for (const Clipper2Lib::PathD& band : bands) {
            std::vector<Vec2> ring;
            for (const Clipper2Lib::PointD& point : band) ring.push_back({point.x, point.y});
            if (inside(p, ring)) {
                covered = true;
                break;
            }
        }
        if (!covered) return false;
    }
    return true;
}

// The area where the rings of a floor area overlap a hole, square metres.
double overlapArea(const std::vector<std::vector<Vec2>>& rings, const Clipper2Lib::PathD& hole)
{
    Clipper2Lib::PathsD subject;
    for (const std::vector<Vec2>& ring : rings) {
        subject.push_back(signedArea(ring) >= 0.0 ? parts::leftPath(ring) : parts::rightPath(ring));
    }
    if (subject.empty()) return 0.0;
    const Clipper2Lib::PathsD common =
        Clipper2Lib::Intersect(subject, Clipper2Lib::PathsD{hole}, Clipper2Lib::FillRule::EvenOdd, 8);
    return std::fabs(Clipper2Lib::Area(common));
}

}

// Whether a void was made for a double height room.
bool isDoubleHeightVoid(const FloorVoid& floorVoid)
{
    return floorVoid.id.compare(0, kDoubleHeightVoidPrefix.size(), kDoubleHeightVoidPrefix) == 0;
}

// The double height rooms of a plan.
std::vector<DoubleHeightRoom> doubleHeightRooms(const Plan& given)
{
    std::vector<DoubleHeightRoom> out;
    const std::optional<Plan> limited = limitedLevels(given);
    const Plan& plan = limited ? *limited : given;
    for (std::size_t i = 0; i + 1 < plan.floors.size(); ++i) {
        const Floor& floor = plan.floors[i];
        const Floor& upper = plan.floors[i + 1];
        const Clipper2Lib::PathsD bands = continuingBands(upper);
        for (const Room& room : floor.rooms) {
            if (!room.ceilingHeight) continue;
            const RoomLevel level = roomLevel(floor, room);
            if (level.ceiling <= floor.ceilingHeight + 1e-9) continue;
            const std::vector<Vec2> ring = largestOuter(roomShape(floor, room));
            if (ring.size() < 3 || signedArea(ring) < kMinOpeningArea) continue;

            DoubleHeightRoom d;
            d.floor = floor.id;
            d.room = room.id;
            d.upperFloor = upper.id;
            d.floorIndex = i;
            d.ceiling = level.ceiling;
            d.storey = floor.ceilingHeight;
            d.opening.id = std::string(kDoubleHeightVoidPrefix) + room.id;
            for (const Vec2& p : ring) d.opening.outline.push_back({p.x, p.y});
            d.opening.railing = room.galleryRailing;
            d.opening.railingStyle = room.galleryRailingStyle.value_or("glass");
            d.opening.railingHeight = railingHeightFor(d.opening.railingStyle);
            for (const Id& wallId : room.walls) {
                const Wall* wall = findWall(floor, wallId);
                if (!wall || wall->kind != WallKind::Solid || wall->height) continue;
                if (sharedWithLowRoom(floor, room, wallId)) continue;
                if (coveredAbove(floor, *wall, bands)) continue;
                d.raisedWalls.push_back(wallId);
            }
            out.push_back(std::move(d));
        }
    }
    return out;
}

// The plan with the double height rooms made.
std::optional<Plan> withDoubleHeight(const Plan& plan)
{
    const std::vector<DoubleHeightRoom> rooms = doubleHeightRooms(plan);
    if (rooms.empty()) return std::nullopt;
    const std::optional<Plan> limited = limitedLevels(plan);
    Plan out = limited ? *limited : plan;
    std::map<Id, double> raised;
    for (const DoubleHeightRoom& d : rooms) {
        out.floors[d.floorIndex + 1].voids.push_back(d.opening);
        for (const Id& wallId : d.raisedWalls) {
            double& height = raised[d.floor + "/" + wallId];
            height = std::max(height, d.ceiling);
        }
    }
    for (Floor& floor : out.floors) {
        for (Wall& wall : floor.walls) {
            const auto it = raised.find(floor.id + "/" + wall.id);
            if (it != raised.end()) wall.height = it->second;
        }
    }
    return out;
}

// The problems of the double height rooms of a plan.
std::vector<BuildProblem> doubleHeightProblems(const Plan& plan)
{
    std::vector<BuildProblem> problems;
    const std::optional<Plan> limited = limitedLevels(plan);
    const Plan& built = limited ? *limited : plan;
    for (const DoubleHeightRoom& d : doubleHeightRooms(built)) {
        const Floor* upper = findFloor(built, d.upperFloor);
        if (!upper) continue;
        std::vector<Vec2> ring;
        for (const PlanXY& p : d.opening.outline) ring.push_back({p.x, p.y});
        const Clipper2Lib::PathD hole = parts::leftPath(ring);

        for (const Room& room : upper->rooms) {
            const RoomShape shape = roomShape(*upper, room);
            if (!shape.closed || overlapArea(shape.floorArea, hole) < kOverlapArea) continue;
            problems.push_back(warning("room_over_double_height",
                                       "Room " + room.id + " on " + upper->name + " is over the double height room " + d.room +
                                           ", so part of its floor is cut away. Move it, or keep the gallery railing.",
                                       upper->id, room.id));
        }
        for (const Item& item : upper->items) {
            if (item.onCeiling || item.on) continue;
            if (!inside({item.x, item.y}, ring)) continue;
            problems.push_back(warning("item_over_double_height",
                                       "Item " + item.id + " on " + upper->name + " stands over the double height room " + d.room +
                                           ", where there is no floor. Move it.",
                                       upper->id, item.id));
        }
        for (const Wall& wall : upper->walls) {
            if (wall.kind != WallKind::Solid) continue;
            if (overlapArea(wallOutline(*upper, wall), hole) < kWallOverlapArea) continue;
            problems.push_back(warning("wall_over_double_height",
                                       "Wall " + wall.id + " on " + upper->name + " runs over the double height room " + d.room +
                                           ", where there is no floor to stand on. Move it.",
                                       upper->id, wall.id));
        }
    }
    return problems;
}

}

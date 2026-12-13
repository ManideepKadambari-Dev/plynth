#include "plynth/core/SplitLevels.h"

#include "plynth/core/Openings.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/Storeys.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>

namespace plynth {

namespace {

// How far past a wall face, beyond half its thickness, the probe for the room on a side is put.
constexpr double kSideProbe = 0.1;

// Writes a length in metres with two decimals for a message.
std::string metres(double value)
{
    char text[32];
    std::snprintf(text, sizeof text, "%.2f m", value);
    return text;
}

// The name a message gives a room.
std::string roomLabel(const Room& room)
{
    return "Room " + room.id;
}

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

// The highest the room may stand: the floor's ceiling height less the headroom, never below 0.
double highestOffset(const Floor& floor)
{
    return std::max(0.0, floor.ceilingHeight - kMinRoomHeadroom);
}

// The unit vector of a direction, (1, 0) when it has no length.
Vec2 unitOf(Vec2 v)
{
    const double length = std::hypot(v.x, v.y);
    if (!(length > 1e-12)) return {1.0, 0.0};
    return {v.x / length, v.y / length};
}

// The room that holds a position, empty when none does.
const Room* roomHolding(const Floor& floor, Vec2 position)
{
    const Id id = roomAt(floor, position);
    return id.empty() ? nullptr : findRoom(floor, id);
}

// The highest ceiling a room of floor i may have above the floor's level: the ceiling of the floor above when there is
// one, else the floor's own ceiling height.
double tallestCeiling(const Plan& plan, std::size_t i)
{
    const Floor& floor = plan.floors[i];
    if (i + 1 >= plan.floors.size()) return floor.ceilingHeight;
    return floorRise(floor) + plan.floors[i + 1].ceilingHeight;
}

// Why a ceiling is held to a lower one.
enum class CeilingLimit { None, InSlab, TooTall };

// A room's ceiling above the floor's level held to what can be built, with the reason when it is lowered. Above the
// storey it must reach the floor above (past the slab) or it is held to the storey; it never passes the ceiling of
// the floor above.
double limitedCeiling(const Plan& plan, std::size_t i, double ceiling, CeilingLimit& why)
{
    const Floor& floor = plan.floors[i];
    why = CeilingLimit::None;
    if (ceiling <= floor.ceilingHeight + 1e-9) return ceiling;
    if (i + 1 >= plan.floors.size()) {
        why = CeilingLimit::TooTall;
        return floor.ceilingHeight;
    }
    if (ceiling < floorRise(floor) - 1e-9) {
        why = CeilingLimit::InSlab;
        return floor.ceilingHeight;
    }
    const double top = tallestCeiling(plan, i);
    if (ceiling > top + 1e-9) {
        why = CeilingLimit::TooTall;
        return top;
    }
    return ceiling;
}

}

// The room's floor and ceiling as the build makes them.
RoomLevel roomLevel(const Floor& floor, const Room& room)
{
    const double storey = floor.ceilingHeight;
    double offset = std::clamp(room.levelOffset, -kMaxLevelOffset, kMaxLevelOffset);
    offset = std::min(offset, highestOffset(floor));
    double ceiling = storey;
    if (room.ceilingHeight) ceiling = offset + *room.ceilingHeight;
    ceiling = std::max(ceiling, offset + kMinRoomCeiling);
    return {offset, ceiling};
}

// Whether any room has a level offset or a ceiling height of its own.
bool usesSplitLevels(const Floor& floor)
{
    return std::any_of(floor.rooms.begin(), floor.rooms.end(),
                       [](const Room& r) { return r.levelOffset != 0.0 || r.ceilingHeight.has_value(); });
}

// How far below the floor's level the lowest room floor is.
double lowestLevel(const Floor& floor)
{
    double lowest = 0.0;
    for (const Room& room : floor.rooms) {
        if (room.levelOffset != 0.0) lowest = std::min(lowest, roomLevel(floor, room).floor);
    }
    return lowest;
}

// The level of the room that holds a plan position.
double levelAt(const Floor& floor, Vec2 position)
{
    const bool any = std::any_of(floor.rooms.begin(), floor.rooms.end(), [](const Room& r) { return r.levelOffset != 0.0; });
    if (!any) return 0.0;
    const Room* room = roomHolding(floor, position);
    return room ? roomLevel(floor, *room).floor : 0.0;
}

// The floor and ceiling of the room that holds a position.
RoomLevel roomLevelAt(const Floor& floor, Vec2 position)
{
    if (!usesSplitLevels(floor)) return {0.0, floor.ceilingHeight};
    const Room* room = roomHolding(floor, position);
    return room ? roomLevel(floor, *room) : RoomLevel{0.0, floor.ceilingHeight};
}

// The levels on both sides of an opening.
OpeningLevel openingLevel(const Floor& floor, const Opening& opening)
{
    OpeningLevel out;
    const bool any = std::any_of(floor.rooms.begin(), floor.rooms.end(), [](const Room& r) { return r.levelOffset != 0.0; });
    if (!any) return out;
    const OpeningPlacement placement = openingPlacement(floor, opening);
    if (!placement.valid) return out;
    const Vec2 along = unitOf({placement.end.x - placement.start.x, placement.end.y - placement.start.y});
    const Vec2 right = rightOf(along);
    const double reach = placement.thickness / 2.0 + kSideProbe;
    const Vec2 onRight{placement.centre.x + right.x * reach, placement.centre.y + right.y * reach};
    const Vec2 onLeft{placement.centre.x - right.x * reach, placement.centre.y - right.y * reach};
    out.right = levelAt(floor, onRight);
    out.left = levelAt(floor, onLeft);
    return out;
}

// The openings of a floor that join two levels at the floor.
std::vector<DoorStep> doorSteps(const Floor& floor)
{
    std::vector<DoorStep> steps;
    const bool any = std::any_of(floor.rooms.begin(), floor.rooms.end(), [](const Room& r) { return r.levelOffset != 0.0; });
    if (!any) return steps;
    for (const Opening& opening : floor.openings) {
        if (opening.type == OpeningType::Window || opening.sill > 1e-9) continue;
        const OpeningLevel level = openingLevel(floor, opening);
        if (std::fabs(level.right - level.left) <= kLevelTolerance) continue;
        const OpeningPlacement placement = openingPlacement(floor, opening);
        if (!placement.valid) continue;
        DoorStep step;
        step.opening = opening.id;
        step.centre = placement.centre;
        step.along = unitOf({placement.end.x - placement.start.x, placement.end.y - placement.start.y});
        const Vec2 right = rightOf(step.along);
        const bool rightIsLower = level.right < level.left;
        step.outward = rightIsLower ? right : Vec2{-right.x, -right.y};
        step.width = opening.width;
        step.thickness = placement.thickness;
        step.lower = std::min(level.right, level.left);
        step.upper = std::max(level.right, level.left);
        steps.push_back(step);
    }
    return steps;
}

// The number of risers of steps up a rise.
int doorStepRisers(double rise)
{
    return std::max(1, static_cast<int>(std::ceil(rise / kDoorStepRiser - 1e-9)));
}

// The plan with every level held to what can be built.
std::optional<Plan> limitedLevels(const Plan& plan)
{
    std::optional<Plan> out;
    for (std::size_t i = 0; i < plan.floors.size(); ++i) {
        const Floor& floor = plan.floors[i];
        for (std::size_t r = 0; r < floor.rooms.size(); ++r) {
            const Room& room = floor.rooms[r];
            double offset = room.levelOffset;
            if (i > 0 && offset < 0.0) offset = 0.0;
            offset = std::min(offset, highestOffset(floor));
            std::optional<double> height = room.ceilingHeight;
            if (height) {
                CeilingLimit why = CeilingLimit::None;
                const double ceiling = offset + *height;
                const double allowed = limitedCeiling(plan, i, ceiling, why);
                if (why != CeilingLimit::None) height = allowed - offset;
            }
            if (offset == room.levelOffset && height == room.ceilingHeight) continue;
            if (!out) out = plan;
            out->floors[i].rooms[r].levelOffset = offset;
            out->floors[i].rooms[r].ceilingHeight = height;
        }
    }
    return out;
}

// The problems of the split levels of a plan.
std::vector<BuildProblem> levelProblems(const Plan& plan)
{
    std::vector<BuildProblem> problems;
    for (std::size_t i = 0; i < plan.floors.size(); ++i) {
        const Floor& floor = plan.floors[i];
        for (const Room& room : floor.rooms) {
            double offset = room.levelOffset;
            if (i > 0 && offset < 0.0) {
                problems.push_back(warning("room_level_sunk_in_slab",
                                           roomLabel(room) + " is set " + metres(-offset) +
                                               " lower than its floor, but the slab of the floor below is there, so it is built at the floor's level.",
                                           floor.id, room.id));
                offset = 0.0;
            }
            if (offset > highestOffset(floor) + 1e-9) {
                problems.push_back(warning("room_level_too_high",
                                           roomLabel(room) + " is set " + metres(offset) + " higher than its floor, which leaves less than " +
                                               metres(kMinRoomHeadroom) + " of headroom, so it is built " + metres(highestOffset(floor)) +
                                               " higher.",
                                           floor.id, room.id));
                offset = highestOffset(floor);
            }
            if (room.ceilingHeight) {
                CeilingLimit why = CeilingLimit::None;
                const double ceiling = offset + *room.ceilingHeight;
                const double allowed = limitedCeiling(plan, i, ceiling, why);
                if (why == CeilingLimit::InSlab) {
                    problems.push_back(warning("room_ceiling_in_slab",
                                               roomLabel(room) + " would have its ceiling at " + metres(ceiling) +
                                                   ", inside the slab above, so it stops at the floor's ceiling height of " +
                                                   metres(floor.ceilingHeight) + ". Go up past " + metres(floorRise(floor)) +
                                                   " for a double height room.",
                                               floor.id, room.id));
                } else if (why == CeilingLimit::TooTall && i + 1 < plan.floors.size()) {
                    problems.push_back(warning("room_ceiling_too_tall",
                                               roomLabel(room) + " would have its ceiling at " + metres(ceiling) +
                                                   ", which is past the ceiling of the floor above, so it stops at " + metres(allowed) +
                                                   ". Raise the ceiling height of the floor above for a taller room.",
                                               floor.id, room.id));
                } else if (why == CeilingLimit::TooTall) {
                    problems.push_back(warning("room_ceiling_too_tall",
                                               roomLabel(room) + " would have its ceiling at " + metres(ceiling) +
                                                   ", which goes through the slab above, so it stops at the floor's ceiling height of " +
                                                   metres(floor.ceilingHeight) +
                                                   ". Raise the floor's ceiling height, or put a floor above, for a taller room.",
                                               floor.id, room.id));
                }
            }
        }
    }

    const std::optional<Plan> limited = limitedLevels(plan);
    const Plan& built = limited ? *limited : plan;
    for (const Floor& floor : built.floors) {
        if (!usesSplitLevels(floor)) continue;
        for (const DoorStep& step : doorSteps(floor)) {
            const double rise = step.rise();
            if (floor.stepsAtDoors && rise > kMaxDoorStepRise + 1e-9) {
                problems.push_back(warning("door_step_too_tall",
                                           "Opening " + step.opening + " joins two levels " + metres(rise) +
                                               " apart, more than steps at doors can make (" + metres(kMaxDoorStepRise) +
                                               "), so it has no steps. Use a stair, or make the difference smaller.",
                                           floor.id, step.opening));
            } else if (!floor.stepsAtDoors && rise > kSafeDoorDrop + 1e-9) {
                problems.push_back(warning("door_level_drop",
                                           "Opening " + step.opening + " joins two levels " + metres(rise) +
                                               " apart and steps at doors are off, so there is a drop at the door.",
                                           floor.id, step.opening));
            }
        }
        for (const Opening& opening : floor.openings) {
            const double base = openingLevel(floor, opening).base();
            if (base == 0.0) continue;
            const Wall* wall = findWall(floor, opening.wall);
            if (!wall) continue;
            const double top = wallHeight(floor, *wall);
            if (base + opening.sill + opening.height > top + 1e-9) {
                problems.push_back(warning("opening_above_wall",
                                           "Opening " + opening.id + " stands on a level " + metres(base) +
                                               " above the floor, so its top reaches above its wall. Make it lower or shorter.",
                                           floor.id, opening.id));
            }
        }
    }
    return problems;
}

}

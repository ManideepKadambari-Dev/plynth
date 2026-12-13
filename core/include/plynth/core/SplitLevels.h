#pragma once

#include "BuildProblem.h"
#include "Geometry.h"
#include "Plan.h"

#include <optional>
#include <vector>

namespace plynth {

// Split levels (issue 134): rooms of one floor that stand higher or lower than the floor's level, or have a ceiling
// of their own. Worked out in core from Room::levelOffset and Room::ceilingHeight, so the plan view, the CLI and the
// build agree. A plan that uses neither builds exactly as before: every function here answers 0 or "nothing to do"
// without looking at geometry when no room has a level offset.
//
// What the rules are, in metres above the floor's level (Floor elevation, floorElevations in BuildGeometry.h):
// - A room's floor is at levelOffset. Its ceiling is the floor's ceiling height unless the room has a ceiling_height,
//   which is the room's height from its own floor. roomLevel gives that height as it is; limitedLevels holds it to what
//   can be built. A ceiling above the floor's ceiling height makes the room double height (DoubleHeight.h): it must
//   reach past the slab above (the floor's ceiling height plus its slab thickness) and stops at the ceiling of the
//   floor above, and on a floor with no floor above it is held to the floor's ceiling height. A room keeps
//   kMinRoomHeadroom of headroom, else the offset is lowered. A floor that has a floor below it cannot sink a room
//   into the slab below (limitedLevels).
// - Items, stairs and the heights of ceiling items are measured from the floor of the room they stand in.
// - Openings stand at the higher of the levels they join (the level outside a room is 0), their sill on top of it.
// - Every wall of a floor goes down to the lowest room floor, so a sunken room is walled all round.
// - A door between two levels gets steps on the lower side when Floor::stepsAtDoors is on and the step is not
//   taller than kMaxDoorStepRise.

// The most a step at a door may climb. Above it a stair is the right thing, so no steps are made and the build says so.
inline constexpr double kMaxDoorStepRise = 0.9;

// The depth of one step at a door, and the tallest riser of the steps (the stairs' own, kMaxRiser in Stairs.h).
inline constexpr double kDoorStepGoing = 0.28;
inline constexpr double kDoorStepRiser = 0.19;

// The least height between a room's floor and ceiling that a level offset may leave.
inline constexpr double kMinRoomHeadroom = 2.0;

// The least ceiling height of a room, above its floor, that is still built.
inline constexpr double kMinRoomCeiling = 0.5;

// Two levels closer than this are one level.
inline constexpr double kLevelTolerance = 1e-3;

// A drop at a door with no steps that is reported once it is deeper than this.
inline constexpr double kSafeDoorDrop = 0.45;

// A room's floor and ceiling, in metres above the floor's level.
struct RoomLevel {
    double floor = 0.0;
    double ceiling = 0.0;

    bool operator==(const RoomLevel&) const = default;
};

// The room's floor and ceiling as the build makes them, with the headroom limits above applied. The height of a room
// ceiling above the storey is held by limitedLevels, which has the plan; call roomLevel on its answer.
RoomLevel roomLevel(const Floor& floor, const Room& room);

// Whether any room of the floor has a level offset or a ceiling height of its own. False for every plan before
// plan format 15 that does not use them.
bool usesSplitLevels(const Floor& floor);

// The lowest room floor of the floor, at most 0: how far below the floor's level its walls go down.
double lowestLevel(const Floor& floor);

// The level of the room that holds a plan position, 0 when there is none or the floor uses no split levels.
double levelAt(const Floor& floor, Vec2 position);

// The floor and ceiling, above the floor's level, of the room that holds a plan position: 0 and the storey height
// when there is none or the floor uses no split levels. The plan should be one limitedLevels has held.
RoomLevel roomLevelAt(const Floor& floor, Vec2 position);

// The levels a wall opening joins: the floor level of the room on each side of its wall at the opening, 0 for a
// side that shows into no room. base is the higher of the two.
struct OpeningLevel {
    double right = 0.0;
    double left = 0.0;

    double base() const { return right > left ? right : left; }
};

// Works out the levels of an opening. Both 0 when the floor uses no split levels or the opening has no placement.
OpeningLevel openingLevel(const Floor& floor, const Opening& opening);

// One run of steps at a door between two levels, in plan coordinates.
struct DoorStep {
    Id opening;
    Vec2 centre;   // the opening's centre on the wall's centre line
    Vec2 along;    // unit direction along the wall
    Vec2 outward;  // unit direction from the wall toward the lower level
    double width = 0.0;     // the opening's width
    double thickness = 0.0; // the wall's thickness
    double lower = 0.0;     // the lower floor level
    double upper = 0.0;     // the higher floor level, where the door stands

    double rise() const { return upper - lower; }
};

// Every floor level opening (door, or plain opening with no sill) of the floor whose two sides stand at different
// levels, in the floor's opening order. Empty when the floor uses no split levels.
std::vector<DoorStep> doorSteps(const Floor& floor);

// How many risers the steps up a rise have (at least 1, each at most kDoorStepRiser).
int doorStepRisers(double rise);

// The plan with every room's level held to what can be built: a room on a floor that has a floor below is not sunk
// into the slab below (levelOffset below 0 becomes 0), a level that would leave less than kMinRoomHeadroom
// is lowered, and a ceiling_height above the storey is held (to the storey, or up to the ceiling of the floor above).
// Empty when nothing changes, so a plan that uses no split levels is used as it is.
std::optional<Plan> limitedLevels(const Plan& plan);

// The problems of the split levels of a plan, as the build reports them (step kCheckStep). Codes:
//   room_level_sunk_in_slab (warning)   a room of a floor with a floor below has a negative level offset, so it is
//                                       built at the floor's level
//   room_level_too_high (warning)       the offset leaves less than kMinRoomHeadroom, so it is lowered
//   room_ceiling_too_tall (warning)     the room's ceiling would pass the ceiling of the floor above, or the slab above
//                                       when there is no floor above, so it stops there
//   room_ceiling_in_slab (warning)      the room's ceiling is above the floor's ceiling height but inside the slab above,
//                                       so it stops at the floor's ceiling height
//   door_step_too_tall (warning)        a door between levels differs by more than kMaxDoorStepRise: no steps
//   door_level_drop (warning)           a door between levels has no steps (steps_at_doors off) and a drop deeper than
//                                       kSafeDoorDrop
//   opening_above_wall (warning)        an opening in a raised room reaches above its wall's top
std::vector<BuildProblem> levelProblems(const Plan& plan);

}

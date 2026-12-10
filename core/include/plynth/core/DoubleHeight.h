#pragma once

#include "BuildProblem.h"
#include "Plan.h"

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace plynth {

// Double height rooms (issue 266). A room whose ceiling goes above its floor's ceiling height (Room::ceilingHeight, held
// by limitedLevels in SplitLevels.h) and that has a floor above is double height. It needs no field of its own: the
// room's height is the switch. The build works it out from the plan, so the plan view, the CLI and the build agree:
// - The ceiling rises to the room's ceiling, at most the ceiling of the floor above. It must reach past the slab above
//   the floor (the floor's ceiling height plus its slab thickness), else it is held to the floor's ceiling height.
// - The floor above has an opening over the room's floor area: its floors, the slab between and its own ceiling over
//   the opening are cut away. The opening is a floor void on the upper floor (FloorVoids.h) with the id kDoubleHeightVoidPrefix
//   plus the room's id, made for the build only and never saved. Its guard rail is the room's gallery rail
//   (Room::galleryRailing and galleryRailingStyle), made by the void railing part maker like any void rail.
// - The walls of the room that no wall of the floor above stands over are built up to the room's ceiling. A wall the floor
//   above continues is left at the storey, so no two walls share a face, and so is a wall shared with a room that is not
//   double height (the slab edge and the rail stand over it).
// Works with split levels: the ceiling counts from the room's own floor.
//
// Problems (step kCheckStep, warnings; the object is on the floor above):
//   room_over_double_height  a room of the floor above reaches over the opening
//   item_over_double_height  an item of the floor above stands in the opening
//   wall_over_double_height  a wall of the floor above runs through the opening
// The problems about the ceiling height itself are room_ceiling_too_tall and room_ceiling_in_slab (SplitLevels.h).

// The id prefix of the floor voids made for double height rooms.
inline constexpr std::string_view kDoubleHeightVoidPrefix = "dh_";

// A double height room as the build makes it.
struct DoubleHeightRoom {
    Id floor;                  // the floor of the room
    Id room;
    Id upperFloor;             // the floor above, which has the opening
    std::size_t floorIndex = 0;
    double ceiling = 0.0;      // the ceiling above the floor's level, as built
    double storey = 0.0;       // the floor's ceiling height
    FloorVoid opening;         // the opening on the upper floor, drawn as a void there
    std::vector<Id> raisedWalls; // the walls built up to the ceiling

    bool operator==(const DoubleHeightRoom&) const = default;
};

// Whether a void was made for a double height room, by its id.
bool isDoubleHeightVoid(const FloorVoid& floorVoid);

// The double height rooms of a plan, in floor and room order. The plan is limited first (limitedLevels), so the answer is
// what the build makes. Empty when no room is taller than its floor with a floor above.
std::vector<DoubleHeightRoom> doubleHeightRooms(const Plan& plan);

// The plan with every double height room made: its opening added to the floor above as a void and its walls raised.
// Empty when there is none. Meant for a plan that limitedLevels has already held; the build uses it after that step.
std::optional<Plan> withDoubleHeight(const Plan& plan);

// The problems listed above, in floor order.
std::vector<BuildProblem> doubleHeightProblems(const Plan& plan);

}

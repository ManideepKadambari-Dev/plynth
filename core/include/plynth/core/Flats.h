#pragma once

#include "BuildProblem.h"
#include "Plan.h"

#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Flats (optional, plan format 10: the plan file gets a flats list on a floor only when it has flats): a named group of rooms on one floor with one front door. They only group and
// check; they change no wall, room or build output. A plan without flats builds and exports as before.

inline constexpr std::size_t kMaxFlatName = 64;

// The room type of a corridor: the front door of a flat must open onto a room of this type.
inline constexpr std::string_view kCorridorRoomType = "hall";

// How near a corridor room must come to a stair footprint to count as reaching it, in metres. It covers the
// wall between a corridor and a stair that stands in its own room.
inline constexpr double kCorridorStairReach = 0.5;

// Checks a flat name: 1 to kMaxFlatName characters after trimming spaces, no control characters. InvalidValue.
Status checkFlatName(std::string_view name);

// The name without spaces at both ends.
std::string trimmedFlatName(std::string_view name);

// Checks the values a command may store for a flat of this floor: the name, rooms that are on the floor, each
// once and in no other flat, and a front door that is a door opening of the floor. NotFound for a room or door
// that is not on the floor, AlreadyExists for a room another flat has, InvalidValue for the rest. The flat's own
// id is ignored when looking at other flats.
Status checkFlatValues(const Floor& floor, const Flat& flat);

// The flat that holds a room. Null when there is none.
const Flat* flatOfRoom(const Floor& floor, std::string_view roomId);

// What is wrong with the flats of a floor, in flat order, all warnings (step "check", object the flat id):
//   flat_room_missing            a listed room is gone
//   flat_no_rooms                the flat has no rooms
//   flat_no_front_door           no front door is set
//   flat_front_door_missing      the front door is gone or is no longer a door
//   flat_front_door_not_in_flat  the front door's wall belongs to none of the flat's rooms
//   flat_front_door_no_corridor  the front door does not open onto a corridor room (type "hall") outside the flat
//   flat_corridor_no_stair       the corridor does not reach a stair: no corridor room joined to it by an opening
//                                comes within kCorridorStairReach of a stair footprint on this floor or arriving
//                                at it, or of the outline of a stair core that runs through this floor
// Empty for a floor without flats.
std::vector<BuildProblem> flatProblems(const Plan& plan, const Floor& floor);

}

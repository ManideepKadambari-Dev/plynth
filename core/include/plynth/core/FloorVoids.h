#pragma once

#include "BuildGeometry.h"
#include "Plan.h"
#include "Status.h"

#include <cstddef>
#include <string>
#include <vector>

namespace plynth {

// Floor voids (issue 133, plan 0.4.3; Floor::voids, "voids" in plan.json, written only when there are some). A void
// is drawn on the floor whose floor it opens and runs up to toFloor: it cuts that floor, the ceiling and slab below
// it, and every floor, ceiling and slab up to toFloor. Its well sides take the stair well material. A guard rail in
// a railing style stands on every floor it opens, along the free edges only, never along a wall.
//
// The part maker "void_railings" (order 31, kind "void_railing", group "structure") builds the rails. The part asset
// host "floor_void" has the roles post (fit Post at every post place) and panel (fit Panel in each gap between posts).
// The commands are AddFloorVoidCommand and SetFloorVoidCommand (commands/FloorVoidCommands.h) and
// RemoveFloorVoidCommand (commands/RemoveObjectCommands.h); a delete removes a void named in its list, and copying
// a floor copies its voids with new ids and this floor only.
//
// The rail runs along every stretch of the void's outline that lies no nearer than 0.02 m to a wall of that floor
// (openDeckEdges, Railings.h), pushed out 0.05 m onto the floor.
//
// Problems (object the void, on the floor it is drawn on):
//   void_outline_invalid (error: the outline crosses itself or its values are bad; it is left out),
//   void_on_lowest_floor (warning: nothing below it to open into; it is left out),
//   void_floor_missing (warning: toFloor is gone or not above; it opens its own floor only),
//   void_railing_style_unknown (warning: glass rails are built).
//
// A void made for a double height room (DoubleHeight.h, id prefix kDoubleHeightVoidPrefix) cuts differently: the floor and
// the ceiling of the floor it is drawn on and the slab below it, but not the ceiling of the room below, which rises to
// the room's own ceiling.

// Checks the values of a void as plain sentences, with where starting at path (empty: no where). These are the rules
// of plan.json.
Status checkFloorVoidValues(const FloorVoid& floorVoid, const std::string& path);

// The same, and also: the outline is simple and inside the floor, and toFloor is a floor above this one. Commands use
// this one.
Status checkFloorVoid(const FloorVoid& floorVoid, const Plan& plan, const Floor& floor);

// The holes the voids of a plan cut on one floor, in world coordinates: in the floor of its rooms, in the ceiling of
// its rooms, and in the slab above it.
struct FloorVoidHoles {
    std::vector<WorldPolygon> floorHoles;
    std::vector<WorldPolygon> ceilingHoles;
    std::vector<WorldPolygon> slabHoles;

    bool operator==(const FloorVoidHoles&) const = default;
};

// The holes every void of the plan cuts on floor floorIndex at levels (floorElevations). Empty without voids.
FloorVoidHoles floorVoidHoles(const Plan& plan, std::size_t floorIndex, const std::vector<double>& levels);

}

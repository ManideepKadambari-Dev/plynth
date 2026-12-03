#pragma once

#include "BuildGeometry.h"
#include "Plan.h"
#include "Project.h"
#include "Status.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace plynth {

// Stair cores (issue 103). A core is a plan level entry (Plan::stairCores, "stair_cores" in plan.json, written
// only when there are some) that builds walls round a stair through a range of floors and one shaft through every
// slab in that range. A plan without cores is built exactly as before.
//
// Nothing is stored on the floors. At build time withStairCores returns a copy of the project in which every
// floor of each core's range has the core's walls (one point per outline point, one wall per outline edge, ids
// <core>_<floor>_p<n> and <core>_<floor>_w<n>), a door in the wall of doorEdge (<core>_<floor>_d, in the middle
// of the edge, swinging outward) and, on the lowest and the highest floor of the range, a room
// <core>_<floor>_r so the floor of the foot of the stair and the ceiling under the roof exist. Walls use the
// core's thickness and material on both faces and the floor's ceiling height. So walls, openings, doors, trim,
// collision and exports are the ones every other wall has. The core knows nothing of the stairs inside it: they
// are ordinary stairs of the floors, and a stair spanning several floors or a landing is whatever those stairs
// make.
//
// The shaft: for every floor from the lowest of the range up to the one below the highest, the slab above that
// floor (slabBuild), the ceiling of rooms on that floor and the floor of rooms on the floor above get a hole of
// the outline pushed in by half the thickness, which is the clear area inside the walls. A core on one floor
// has walls and a door but no shaft.
//
// Problems (stairCoreProblems), object the core:
//   stair_core_floor_missing (warning: a floor of the range is not in the plan, or fromFloor is above toFloor;
//     the core is not built),
//   stair_core_outline_invalid (error: the outline crosses itself or has no area; the core is not built).

inline constexpr double kMinCoreThickness = 0.05; // metres
inline constexpr double kMaxCoreThickness = 1.0;
inline constexpr double kMinCoreDoorWidth = 0.5;
inline constexpr double kMaxCoreDoorWidth = 3.0;
inline constexpr double kMinCoreDoorHeight = 1.5;
inline constexpr double kMaxCoreDoorHeight = 4.0;
// The wall left at each end of the door's edge, beyond half the thickness of the walls that meet there.
inline constexpr double kCoreDoorMargin = 0.1;

// Lifts (issue 112, plan 0.4.1). A core of kind Lift is a lift shaft: the same walls and shaft through the range of
// floors, plus a pit of pitDepth below the lowest floor's level, an overrun of overrun above the highest floor's
// ceiling through its roof, a lift door on each floor and, when car is set, a car at the lowest floor. In the build
// copy a lift has no rooms (the shaft stays open from the pit to the overrun) and its doors are plain openings. The
// slab under the lowest floor (when there is a pit and a floor below) and the slab above the highest floor (when
// there is an overrun) get the shaft cut through them too.
//
// The part maker "lift_shafts" (order 26, kind "lift_shaft", group "structure") makes one part per lift and floor of
// its range, <floor>_<core>_Lift: on each floor the lift door in its opening (a frame and two closed leaves, in the
// Lift_Door slot with the neutral look of a handle), on the lowest floor the pit (walls and floor under the core's
// outline, down to pitDepth below the level) and the car (a box inside the shaft, in the Lift_Car slot), on the
// highest floor the overrun (walls from the top of the slab above to overrun above the ceiling, and a lid), with
// roof cuts where the overrun passes through the roofs of that floor. Pit and overrun walls use the core's
// material. The lift_door role (fit Box in each floor's door) and the car role (fit Box inside the shaft) take a
// library asset (PartAssets.h); Plynth's door or car is built when none is set or it cannot fit.
inline constexpr double kMaxPitDepth = 3.0;  // metres, 0 for no pit
inline constexpr double kMaxOverrun = 6.0;   // metres, 0 for no overrun
inline constexpr double kLiftLidThickness = 0.2;
inline constexpr double kLiftCarGap = 0.05;      // between the car and the shaft walls
inline constexpr double kLiftCarHeadroom = 0.3;  // the car is this much higher than the door

// Checks the values of a core as plain sentences, with where starting at path (empty: no where). The outline
// has at least three finite points and more than 0.01 square metres, the ranges above, doorEdge is an edge of
// the outline, both floors are named, the material is a well formed name, pitDepth and overrun from 0 to
// kMaxPitDepth and kMaxOverrun. These are the rules of plan.json.
// Whether the outline crosses itself and whether the floors exist are not checked here (stairCoreProblems).
Status checkStairCoreValues(const StairCore& core, const std::string& path);

// The same, without a where, and also that the door's edge is long enough for the door (the door width, the
// thickness and kCoreDoorMargin at each end). Commands use this one; a file whose door no longer fits still opens,
// and the build says the door does not fit.
Status checkStairCore(const StairCore& core);

// The names of the four sides, "north" (the smaller y, the top of the plan), "east", "south" and "west".
// doorEdgeForSide gives the edge of the outline whose middle lies furthest toward a side; empty for another name
// or an outline of fewer than three points.
std::optional<int> doorEdgeForSide(const std::vector<PlanXY>& outline, std::string_view side);

// The edge a rectangle outline from its corner (x, y) of the given size has on each side: its points run
// (x, y), (x + width, y), (x + width, y + depth), (x, y + depth). A rectangle's outline in plan metres.
std::vector<PlanXY> rectangleOutline(double x, double y, double width, double depth);

// Where the core's floors are in plan order, lowest and highest, from the floors the core names. Empty when one
// is missing or the lower one is named as the upper.
std::optional<std::pair<std::size_t, std::size_t>> stairCoreRange(const Plan& plan, const StairCore& core);

struct StairCoreProblem {
    Id core;
    std::string code;
    bool error = false;
    std::string message; // one plain sentence

    bool operator==(const StairCoreProblem&) const = default;
};

// Every problem of every core of the plan, in core order.
std::vector<StairCoreProblem> stairCoreProblems(const Plan& plan);

// The clear area inside the walls of a core, plan metres: the outline pushed in by half the thickness, the
// largest piece. Empty when nothing is left.
std::vector<Vec2> stairCoreShaft(const StairCore& core);

// The shafts that cut the slab above the floor at floorIndex, plan metres, one ring each, with the extra slabs of
// lifts above. Cores that are not built (problems) cut nothing.
std::vector<std::vector<Vec2>> stairCoreShafts(const Plan& plan, std::size_t floorIndex);

// The same as world polygons (anticlockwise outline, no holes), for cutting room floors and ceilings.
std::vector<WorldPolygon> stairCoreShaftHoles(const Plan& plan, std::size_t floorIndex);

// The project to build: a copy with the walls, doors and rooms of every core that can be built added to the
// floors of its range, as described above. Without cores it is an unchanged copy.
Project withStairCores(const Project& project);

}

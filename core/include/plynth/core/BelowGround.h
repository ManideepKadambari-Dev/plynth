#pragma once

#include "Plan.h"
#include "Status.h"

#include <string>
#include <vector>

namespace plynth {

// Floors below ground, light wells and stairs that go down (plan 0.4.0, optional keys of format 10).
//
// A floor lies below ground when it comes before the ground level floor in plan order (groundLevelFloor in
// Plan.h); its level is below zero (floorElevations in BuildGeometry.h). Its walls hold back the earth: the
// outside face of a wall on the edge of the floor is against the ground, so an opening there has nothing to look
// onto and the build warns about it, unless it opens onto a light well, a stair or ramp of the same floor, or a
// courtyard of the floor.
//
// A light well (LightWell in Plan.h) is an outline on the plan of a floor below ground, dug from ground level
// down to that floor's level, or down to depth metres below ground when depth is set. The part maker
// "light_wells" (order 72, kind "light_well", group "surfaces"), core/src/parts/makers/LightWellParts.cpp, gives
// one part <floor>_<well>_LightWell: a floor slab kLightWellFloorThickness thick under the bottom, retaining walls
// round the outline wallThickness thick from the bottom of that slab up to ground level, and, with grating on,
// bars across the top. The site ground is cut round the walls (Site.h). Collision: the slab, the walls, and the
// grating when there is one. Problems (object the well): light_well_not_below_ground (warning: the floor is not
// below ground, so the well is left out), light_well_outline_invalid (error: the outline crosses itself or has no
// area, so the well is left out).
//
// A stair that goes down (Stair::down) is marked on the upper floor and stands on the floor below it, climbing to
// the floor it is marked on. It uses the frame of a stair of the floor below: x and y are the middle of the front
// edge of its bottom step, rotation the direction of the climb. withStairFlights (Stairs.h) writes it into the
// floor below, so holes, railings and every check treat it like any stair. With no floor below it is not built
// (stair_down_no_floor, error). It cannot also have a rise or a toFloor.

inline constexpr double kMinLightWellDepth = 0.2;   // metres
inline constexpr double kMaxLightWellDepth = 30.0;
inline constexpr double kMinLightWellWall = 0.05;
inline constexpr double kMaxLightWellWall = 1.0;
inline constexpr double kLightWellFloorThickness = 0.15; // the slab under the bottom

// How far past the middle of a wall a probe point is put to see what lies against its face, beyond half the
// wall's thickness, in metres.
inline constexpr double kBelowGroundProbe = 0.2;

// Says what is wrong with the values of a light well as a plain sentence, with path in the status when it is not empty.
// Checks the outline has at least three finite points and more than 0.01 square metres, wallThickness from 0.05 to
// 1, depth from 0.2 to 30 when set, and a well formed material name.
Status checkLightWellValues(const LightWell& well, const std::string& path);

// The same, without a path, and also that the outline does not cross itself. Commands use this one. The plan and
// floor are given for the rules that need them; being below ground is a build warning, not a refusal.
Status checkLightWell(const LightWell& well, const Plan& plan, const Floor& floor);

// Something wrong with a light well or an opening below ground that the build reports.
struct BelowGroundProblem {
    Id object;           // the light well or opening
    std::string code;
    bool error = false;
    std::string message; // one plain sentence

    bool operator==(const BelowGroundProblem&) const = default;
};

// Says whether a floor lies below the ground level floor.
bool floorBelowGround(const Plan& plan, const Floor& floor);

// The problems of the light wells of a floor, in list order: light_well_not_below_ground and
// light_well_outline_invalid.
std::vector<BelowGroundProblem> lightWellProblems(const Plan& plan, const Floor& floor);

// The light wells of a floor that are built: the floor is below ground, the outline is simple and the values are
// ok. Pointers into the floor, in list order.
std::vector<const LightWell*> builtLightWells(const Plan& plan, const Floor& floor);

// The openings of a floor below ground whose wall has the earth against one face, with nothing to open onto
// (opening_below_ground, warning), in opening order. Empty for a floor at or above ground level.
std::vector<BelowGroundProblem> belowGroundOpeningProblems(const Plan& plan, const Floor& floor);

// The floor a stair marked down on this floor descends to: the floor below. Null when the stair does not go down
// or there is no floor below.
const Floor* stairDownTarget(const Plan& plan, const Floor& floor, const Stair& stair);

// The height (world Z) of the floor of a light well's pit: depth metres below ground when set, otherwise the
// level of the floor it belongs to.
double lightWellBottom(const LightWell& well, double level);

}

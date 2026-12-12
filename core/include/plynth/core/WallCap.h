#pragma once

#include "BuildProblem.h"
#include "Plan.h"

#include <optional>
#include <vector>

namespace plynth {

// Walls set taller than their storey under a floor above. A wall whose own height (Wall::height) is above its floor's
// ceiling height would go up through the slab and into the rooms above, where its faces lie in the floor, skirting and
// walls of the floor above and flicker. Where the floor above covers the wall (any point of its centre line, 5 cm in
// from each end, lies in floorFootprint of the next floor and in none of that floor's voids), the build holds the wall
// to its floor's ceiling height, where the slab starts. A wall of a double height room (DoubleHeight.h) is left alone:
// that room's own rules raise or hold it. The plan keeps what was set.
//
// Problem (step kCheckStep, warning, object the wall):
//   wall_above_storey  a wall set taller than its storey has the floor above over it, so it is built to the ceiling

// A wall the build holds to its storey.
struct CappedWall {
    Id floor;
    Id wall;
    double asked = 0.0; // the wall's own height
    double built = 0.0; // the height it is built to: the floor's ceiling height

    bool operator==(const CappedWall&) const = default;
};

// The walls held to their storey, in floor and wall order.
std::vector<CappedWall> cappedWalls(const Plan& plan);

// The plan with those walls held to their storey, or empty when there is none.
std::optional<Plan> withCappedWalls(const Plan& plan);

// The wall_above_storey warnings, one for each capped wall.
std::vector<BuildProblem> cappedWallProblems(const Plan& plan);

}

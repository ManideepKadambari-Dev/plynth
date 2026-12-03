#pragma once

#include "BuildGeometry.h"
#include "BuildParts.h"
#include "Plan.h"
#include "Project.h"
#include "Status.h"

#include <cstddef>
#include <string>
#include <vector>

namespace plynth {

// Ruins (issue 113, plan 0.4.1). Plan::ruin ("ruin" in plan.json, written only when set) builds a ruined version of
// the whole building, the same each time for the same seed: seeded breaks along wall tops and round openings, broken
// roof sections and slab holes by amount, glass and doors left out, and rubble at the wall feet. It is a setting
// that changes the build, not a copy of the plan. Collision follows the broken walls. Full detail is kept.
//
// withRuins returns the project to build: without a ruin an unchanged copy. ruinFloor works out what one floor loses.
// The part maker "ruin_rubble" (order 90, kind "rubble", group "structure") makes the rubble. The rubble role takes
// a library asset (PartAssets.h, fit Scatter at every heap).

inline constexpr double kMinRuinAmount = 0.05;
inline constexpr double kMaxRuinAmount = 1.0;

// Checks the values of a ruin as plain sentences, with where starting at path (empty: no where).
Status checkRuin(const Ruin& ruin, const std::string& path);

// A cutter shaped like an opening cutter (OpeningCutter in BuildGeometry.h), cut from the walls of one floor the
// same way: right and left are the two rings, one beyond each face of the wall.
struct WallBreak {
    Id wall;
    std::vector<Vec3> right;
    std::vector<Vec3> left;

    bool operator==(const WallBreak&) const = default;
};

// What the ruin takes from one floor.
struct RuinFloor {
    std::vector<WallBreak> breaks;
    std::vector<RoofCut> roofCuts;
    std::vector<WorldPolygon> slabHoles;

    bool operator==(const RuinFloor&) const = default;
};

// What the ruin takes from the floor at floorIndex, given the floors' levels (floorElevations). Empty without a ruin.
RuinFloor ruinFloor(const Project& project, std::size_t floorIndex, const std::vector<double>& levels);

// The project to build, as described above.
Project withRuins(const Project& project);

}

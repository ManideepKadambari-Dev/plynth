#pragma once

#include "BuildGeometry.h"
#include "BuildParts.h"
#include "Collision.h"
#include "Plan.h"
#include "Project.h"
#include "Status.h"
#include "Trim.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Ruins (issue 113, plan 0.4.1). Plan::ruin ("ruin" in plan.json, written only when set) builds a ruined version of
// the whole building, the same each time for the same seed: seeded breaks along wall tops and round openings, broken
// roof sections and slab holes by amount, glass and doors left out, and rubble at the wall feet. It is a setting
// that changes the build, not a copy of the plan. Collision follows the broken walls. Full detail is kept.
//
// The rules, for each floor in plan order (every choice comes from the seed and the ids of what it is about, so
// adding a wall does not change the breaks of another):
// - Round breaks: an opening on a solid wall may get a jagged hole round it that widens it above part of its height
//   and toward its head, but keeps a band of wall over it. The chance and the size grow with amount.
// - Top breaks, only with roofs on: a solid wall standing under a roof section of its own floor (no floor above it)
//   gets jagged breaks down from its top. The slab and the roof over each top break are broken too, so nothing is
//   left standing on air.
// - Holes, only with roofs on: each roof section gets jagged holes through its roof and the slab under it, and the
//   slab between two floors gets holes in the middle of rooms, clear of walls, stairs and the items above.
// - Glass: with glass on, most openings lose their door or window (more with amount); an opening a break reaches
//   always does.
// - Rubble, with rubble on: a heap at the foot of each break on every side that stands on a floor (a room, or the
//   ground for the floor at ground level), and one under each slab hole.
// Breaks keep clear of wall ends and of the walls that meet them. Curved walls follow their curve.
//
// withRuins returns the project to build: without a ruin an unchanged copy. ruinFloor works out what one floor loses.
// The part maker "ruin_rubble" (order 90, kind "rubble", group "structure") makes the rubble. The rubble role takes
// a library asset (PartAssets.h, fit Scatter at every heap), on the part id "ruin".

inline constexpr double kMinRuinAmount = 0.05;
inline constexpr double kMaxRuinAmount = 1.0;

// The part id the rubble and its asset role use (PartAssets.h).
inline constexpr std::string_view kRuinPartId = "ruin";

// Checks the values of a ruin as plain sentences, with where starting at path (empty: no where).
Status checkRuin(const Ruin& ruin, const std::string& path);

// A cutter shaped like an opening cutter (OpeningCutter in BuildGeometry.h), cut from the walls of one floor the
// same way: right and left are the two rings, one beyond each face of the wall. outline is the same ring flat, as
// (distance along the wall's centre line from its from end, world Z), and thickness the wall's, so the worker can
// cut it as it cuts an opening; both are left out of the job when empty.
struct WallBreak {
    Id wall;
    std::vector<Vec3> right;
    std::vector<Vec3> left;
    std::vector<Vec2> outline;
    double thickness = 0.0;

    bool operator==(const WallBreak&) const = default;
};

// A part of a wall the ruin opens, for collision and trim: a convex area across the wall band in world X and Y
// (anticlockwise), open from bottom to top in world Z. trim is false for the open glass of a ruined window, whose
// casings stay.
struct RuinGap {
    std::vector<Vec2> area;
    double bottom = 0.0;
    double top = 0.0;
    bool trim = true;

    bool operator==(const RuinGap&) const = default;
};

// A heap of rubble on a floor. base is the middle of its foot at the floor's level. A heap against a wall has a flat
// back on the wall face and spreads radius out along facing (unit, world) and radius to each side; a free heap
// (facing zero) spreads radius every way. material is the wall's own material for that face, when it names one.
struct RubbleHeap {
    Vec3 base;
    Vec2 facing;
    double radius = 0.0;
    double height = 0.0;
    std::optional<std::string> material;

    bool operator==(const RubbleHeap&) const = default;
};

// What the ruin takes from one floor. roofRims holds, for each entry of roofCuts, the faces that close the roof's
// thickness round the hole (RoofPart::Edge), added to the roof section the cut belongs to. slabHoles are cut from
// the slab above the floor, the floor's ceilings and the next floor's floors. ruinedOpenings (sorted) lose their
// fill and catalog asset (OpeningBuild::ruined).
struct RuinFloor {
    std::vector<WallBreak> breaks;
    std::vector<RoofCut> roofCuts;
    std::vector<WorldPolygon> slabHoles;
    std::vector<std::vector<RoofFace>> roofRims;
    std::vector<Id> ruinedOpenings;
    std::vector<RuinGap> gaps;
    std::vector<RubbleHeap> heaps;

    bool operator==(const RuinFloor&) const = default;
};

// What the ruin takes from the floor at floorIndex, given the floors' levels (floorElevations) and the floor's roofs
// before any cut (Roofs.h floorRoofs), which the rims follow. Empty without a ruin.
RuinFloor ruinFloor(const Project& project, std::size_t floorIndex, const std::vector<double>& levels,
                    const std::vector<RoofBuild>& roofs);

// The same, working out the floor's roofs itself.
RuinFloor ruinFloor(const Project& project, std::size_t floorIndex, const std::vector<double>& levels);

// The project to build, as described above. The plan itself is built as it is: the ruin changes the build through
// ruinFloor.
Project withRuins(const Project& project);

// Cuts the ruin's holes out of a floor's roof sections and adds the rims round them.
void applyRuinToRoofs(std::vector<RoofBuild>& roofs, const RuinFloor& ruin);

// Leaves out each trim sweep that runs through a gap of the ruin (a cornice over a broken top, a casing round a
// broken opening). A kind left with no sweep goes.
void dropRuinedTrim(std::vector<TrimBuild>& trim, const std::vector<RuinGap>& gaps);

// Opens the gaps in a floor's wall collision (CollisionTargetKind::Walls): each piece a gap reaches is cut, the part
// inside the gap keeping only what lies below its bottom and above its top.
void cutRuinCollision(std::vector<CollisionShape>& shapes, const std::vector<RuinGap>& gaps);

}

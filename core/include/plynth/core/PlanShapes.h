#pragma once

#include "Plan.h"
#include "Status.h"

#include <string>

namespace plynth {

// The plan format 15 shape fields (0.5.3). They are the shared data layer of the shape features; the geometry of each
// is built by its own feature:
//   Room::levelOffset and Floor::stepsAtDoors   split levels (issue 134)
//   Opening::jali                               patterned screens (issue 135)
//   Wall::lean and Wall::batter                 sloped and leaning walls (issue 136)
//   Floor::shells                               shell buildings (issue 141)
//   Floor::decals                               decals (issue 125)
// Every field is optional in plan.json, written only when it is not at its default, so a plan that uses none of
// them has the same bytes as before and builds as before. The commands are in commands/ShapeCommands.h.
//
// Each check gives the first problem as a plain sentence, with where starting at path (empty path: no where). These
// are the rules of plan.json; commands use them too. None of them looks at the rest of the plan: whether a wall of a
// decal still exists, or a room has a wall at the other level, is reported by the build of that feature.

// A room's level offset: finite and from -kMaxLevelOffset to kMaxLevelOffset metres.
Status checkLevelOffset(double offset, const std::string& path);

// A room's own ceiling height against the ceiling height of its floor: finite, from half to three times the floor's, and
// at most 30 metres.
Status checkRoomCeilingHeight(double height, double floorCeilingHeight, const std::string& path);

// A wall's lean and batter: both finite, lean within kMaxWallLean degrees and batter within kMaxWallBatter metres.
Status checkWallLean(double lean, double batter, const std::string& path);

// A batter against the thickness of its wall: a wall keeps at least kMinWallTopThickness at its top, so thickness less
// twice a positive batter must not fall below it. The wall commands refuse a batter that does not fit. checkPlan
// does not apply it, so a wall made thinner later still loads; the build of sloped walls reports it then.
Status checkBatterFits(double batter, double thickness, const std::string& path);

// A jali fill: pattern a well formed name, "image" takes an image path and any other pattern none, the image path
// relative with forward slashes and no "..", thickness from 0.005 to 0.5 metres, depth from 0.002 metres up to the
// thickness. The asset is checked with checkPartAssetValues by the caller.
Status checkJaliValues(const JaliFill& jali, const std::string& path);

// A decal: decal a well formed name, a wall decal names its wall (a well formed id) and side and a floor or ceiling
// decal names neither, x, y and z finite, z from 0 (and 0 on a floor or ceiling), width and height from 0.01 to 20
// metres, rotation from 0 up to 360 degrees, style a well formed name when set. The asset is checked by the caller.
Status checkDecalValues(const Decal& decal, const std::string& path);

// A shell: type a well formed name, an outline of at least three points with an area above 0.01 square metres, rise
// from 0.1 to 50 metres, thickness from 0.02 to 3 metres, material well formed when set, at most kMaxShellOpenings
// openings, each with a well formed id, a shape that is a well formed name, angle from 0 up to 360, width from 0.2 to 20,
// height from 0.2 to 50 and sill from 0 metres. Opening ids are not checked for being unique here; checkPlan does.
Status checkShellValues(const Shell& shell, const std::string& path);

}

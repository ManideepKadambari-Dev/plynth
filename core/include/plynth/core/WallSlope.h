#pragma once

#include "BuildGeometry.h"
#include "BuildProblem.h"
#include "Plan.h"

#include <optional>
#include <vector>

namespace plynth {

// Leaning and battered walls (plan format 15, issue 136). A wall's lean tips it sideways from its foot: the top
// of the centre line moves tan(lean) metres for each metre of height toward the wall's right side (positive) or
// its left. A wall's batter pulls the top of both faces in by that many metres at the wall's own height (positive
// narrows it, negative flares it), in a straight line from the foot. Both faces of a wall are flat planes, so the
// wall solid is a prism whose side faces are planar.

// The lean and batter a wall is built with. The batter is the wall's own, less when it would leave the top
// thinner than kMinWallTopThickness (checkPlan does not look at that, only SetWallLeanCommand does, so a wall made
// thinner later can still ask for too much); clamped says it was reduced.
struct WallSlope {
    double lean = 0.0;   // degrees
    double batter = 0.0; // metres
    bool clamped = false;

    // True when the wall is not upright.
    bool sloped() const { return lean != 0.0 || batter != 0.0; }
};

// The slope a wall is built with, from its lean and batter.
WallSlope wallSlope(const Wall& wall);

// How far, for each metre of height, a wall face moves outward (away from the wall's middle) at its top.
// side is the face; an empty side is an end face, which stays upright. wallHeight is the wall's own height, the
// level at which the batter is reached.
double faceOutwardPerMetre(const WallSlope& slope, std::optional<WallSide> side, double wallHeight);

// Works out the slope of every corner of every ring of the solids (WallRing::slope) from the walls their edges
// belong to. A corner is where the two faces' sloped planes meet, so faces of leaning walls, battered walls and
// upright walls close without gaps. Does nothing when no wall of the floor is sloped.
void applyWallSlopes(const Floor& floor, std::vector<WallSolid>& solids);

// The sideways move per metre of height at a world position on the boundary of the solids, from the nearest ring
// edge within kSlopeReach (the move at its two ends blended along it). 0,0 for a position that is not on a ring.
Vec2 slopeAt(const std::vector<WallSolid>& solids, Vec2 position);

// Moves the corners of a room's ceiling that lie on the faces of sloped walls to where those faces are at the
// ceiling's height above the floor's level, so the ceiling meets the top of the wall without a gap or an overlap.
void followWallTops(RoomBuild& room, const std::vector<WallSolid>& solids, double height);

// Whether a floor has a wall that is not upright and is built as a solid.
bool floorHasSlopedWalls(const Floor& floor);

// How near a ring edge a position must be for slopeAt to use it, in metres.
inline constexpr double kSlopeReach = 2e-3;

// How a wall's centre line moves sideways at a height above its foot: toward its right side, in metres. Zero for
// an upright wall. This is what an opening's cut and its fill follow.
double leanShiftAt(const Wall& wall, double height);

// The problems of the sloped walls of a floor, for the build and the floor's properties (step kCheckStep):
// wall_top_too_thin (warning, object the wall: the batter would leave the top thinner than kMinWallTopThickness,
// so the wall is built with the largest batter that keeps it) and opening_outside_sloped_wall (warning, object the
// opening: the asset's depth across the wall reaches past the face of a battered wall at the top of the opening).
std::vector<BuildProblem> slopedWallProblems(const Floor& floor);

// How far a wall's face lies from its foot centre line at a height above its foot, toward the wall's right side
// (positive) for side 1, the right face, or side -1, the left face: the lean shift plus or minus half the thickness
// there. Trim and facade parts that follow a face use it. For an upright wall it is side * thickness / 2.
double faceOffsetAt(const Floor& floor, const Wall& wall, double side, double height);

// Whether a wall leans or has a batter.
inline bool wallIsSloped(const Wall& wall) { return wall.lean != 0.0 || wall.batter != 0.0; }

// The thickness of a wall at a height above its foot: its own thickness less twice the batter reached by then.
double thicknessAt(const Floor& floor, const Wall& wall, double height);

}

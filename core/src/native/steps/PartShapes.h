#pragma once

#include "plynth/core/BuildParts.h"
#include "plynth/core/Collision.h"
#include "plynth/core/Trim.h"

#include <vector>

// Collision worked out from the plan's own shapes, so a hole or an inside corner always stays open.
namespace plynth::nativecollision {

// Adds the collision of a part from its shape: every prism cut into convex pieces round its holes, every sweep as one
// hull or more for each straight piece, and every face as thin plates that lie behind it, round its holes.
void addPartShape(const BuildPart& part, std::vector<CollisionPiece>& pieces, std::vector<std::vector<Vec3>>& hulls);

// Adds the hulls of a swept profile: one for each straight piece of its path, more where the profile is hollow.
void addSweepShape(const Sweep& sweep, std::vector<std::vector<Vec3>>& hulls);

}

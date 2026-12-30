#pragma once

#include "plynth/core/native/NativeBuild.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace plynth::nativecollision {

// The slope of each straight stair built from a library asset, in world points, by floor and stair.
using StairSlopes = std::map<std::pair<Id, Id>, std::vector<Vec3>>;

// Whether the scene holds a library asset placed as a stair of a floor.
bool hasAssetStair(const NativeScene& scene, const Id& floor, const Id& stair);

// Gives every placed library mesh its collision: the shapes the asset's own file brought, else the plan's slope for a
// straight stair, else what the rule of its kind says (CollisionRules.h). A mesh placed in two ways that need different
// collision becomes two meshes. Doors, windows and the far version are left alone. Gives the number of meshes with
// collision.
int setLibraryCollision(NativeScene& scene, const StairSlopes& slopes);

}

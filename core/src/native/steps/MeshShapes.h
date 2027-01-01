#pragma once

#include "plynth/core/native/NativeMesh.h"

#include <vector>

// Collision worked out from a finished mesh, for the meshes the plan knows nothing about (library assets). No shape
// covers a gap in the mesh.
namespace plynth::nativecollision {

// Convex shapes that follow a mesh: a separate closed convex piece gives its own hull, everything else gives boxes along
// its faces, each no larger than the faces inside it. Empty for a mesh with no faces.
std::vector<std::vector<Float3>> followShapes(const NativeMesh& mesh);

// One convex hull round a mesh, at most 64 points. Empty when the mesh is flat.
std::vector<Float3> hullShape(const NativeMesh& mesh);

// Whether a mesh is one closed solid that is convex, give or take the slack in metres.
bool isConvexSolid(const NativeMesh& mesh, double slack);

}

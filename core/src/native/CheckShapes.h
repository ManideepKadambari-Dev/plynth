#pragma once

#include "plynth/core/native/NativeMesh.h"

#include <vector>

namespace plynth {

// Says whether two triangles of a mesh cover the same spot of its material UVs, inside the 0 to 1 square. Each triangle
// is tested at the centre of the pixels of a 256 by 256 grid and a pixel on a shared edge counts for neither, so
// triangles that only touch do not overlap.
bool uvsOverlap(const NativeMesh& mesh);

// Says whether the corner points of a collision piece hold no volume: fewer than four, or all within 0.001 mm of one plane.
// The engine closes the points into their convex hull, which a flat piece does not have.
bool hullIsFlat(const std::vector<Float3>& points);

}

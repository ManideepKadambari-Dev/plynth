#pragma once

#include "StepKit.h"

namespace plynth::nativekit {

// Smooth normals with hard edges where faces meet at more than 30 degrees: at each corner the normals of the faces
// of one smooth group are added with their areas as weights. Corners that end up equal are shared again.
void weightedNormals(NativeMesh& mesh);

// The normals of a floor's walls without weighted normals: every face flat, but the segments of a curved wall shade as one
// smooth surface where they meet each other or a face beside them at less than 20 degrees.
void wallNormals(NativeMesh& mesh, const FloorBuild& floor);

}

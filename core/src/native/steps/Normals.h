#pragma once

#include "StepKit.h"

namespace plynth::nativekit {

// Smooth normals with hard edges where faces meet at more than 30 degrees: at each corner the normals of the faces
// of one smooth group are added with their areas as weights. Corners that end up equal are shared again.
void weightedNormals(NativeMesh& mesh);

}

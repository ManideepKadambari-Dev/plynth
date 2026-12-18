#pragma once

#include "StepKit.h"

namespace plynth::nativekit {

// Adds the lightmap UV set (uvs[1], inside the 0 to 1 square, islands 2 texels apart at 16 texels a metre) with
// xatlas. Corners on a seam are split, so vertices are renumbered; the triangles keep their order and slots. False,
// with the mesh untouched, when it could not be done.
bool addLightmapUvs(NativeMesh& mesh);

}

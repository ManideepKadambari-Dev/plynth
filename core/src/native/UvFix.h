#pragma once

#include "plynth/core/native/NativeMesh.h"

namespace plynth::nativeuv {

// Gives a mesh usable UVs, as blender/plynth/exporting/fix_uvs.py does for the Blender export. A mesh without a
// material UV map gets one in metres on the world plane each triangle faces most. A triangle whose UVs have no area
// takes them from another non lightmap UV set where that set has area, else they are projected the same way.
// Vertices are copied where two triangles need different UVs, so no other triangle changes. LOD levels of a changed
// mesh are dropped because their vertices no longer match. Returns the number of triangles changed, 0 when none.
long long fixMeshUvs(NativeMesh& mesh);

}

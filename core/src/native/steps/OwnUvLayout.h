#pragma once

#include "LightmapUvs.h"

#include <optional>

namespace plynth {

struct NativeMesh;

namespace nativekit {

// Makes a UV map for baked light from the UV pieces a mesh already has, instead of cutting the surface up anew: every
// piece gets the same share of the picture for its size, a piece that lies over itself is split, and faces without usable
// UVs are laid flat by their direction. Seconds for a model of millions of triangles. Nothing when it does not work out.
std::optional<LightmapLayout> makeOwnUvLayout(const NativeMesh& mesh, double texelsPerMetre, int paddingTexels);

}

}

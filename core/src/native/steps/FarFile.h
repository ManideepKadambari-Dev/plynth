#pragma once

#include "plynth/core/Status.h"
#include "plynth/core/native/NativeBuild.h"

namespace plynth::nativeexport {

struct State;

// Makes the far version of a plain export as a file of its own, <Stem>_Far.glb with its baked picture inside, and leaves the
// building's scene as it was, so the building's own files never hold it. The picture and the window glow also go into
// Textures. A run that only checks makes nothing.
Status writeFarFile(NativeBuildContext& context, State& state);

}

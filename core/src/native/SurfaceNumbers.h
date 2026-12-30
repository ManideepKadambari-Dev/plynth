#pragma once

#include "plynth/core/Library.h"
#include "plynth/core/catalog/MaterialMaps.h"
#include "plynth/core/native/NativeScene.h"

#include <optional>

namespace plynth {

// The numbers that go with the extra maps of a material (glow strength, height, refraction and so on), from the info.json
// of the library material or asset it came from. Empty for a neutral look and when the library does not say.
std::optional<MaterialSurface> nativeSurfaceNumbers(const NativeMaterial& material, const LibraryPaths& library);

}

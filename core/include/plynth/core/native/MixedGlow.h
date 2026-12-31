#pragma once

#include "plynth/core/native/NativeScene.h"

#include <filesystem>

namespace plynth {

// Takes away the glow of materials that never had one. Assets imported before 0.7.0 got a flat grey glow picture at
// strength 1 when the store's material mixed two materials without glow. A picture is dropped only when Plynth baked it
// itself, its strength is exactly 1 and it is one grey; a real lamp's glow has a colour, is pure white or is stronger.
void dropMixedGlow(const std::filesystem::path& assetFolder, NativeScene& scene);

}

#pragma once

#include "plynth/core/native/NativeScene.h"

#include <filesystem>

namespace plynth {

// Takes away the glow of materials that never had one. Assets imported before 0.7.0 got a flat grey glow picture at
// strength 1 when the store's material mixed two materials without glow. A picture is dropped only when Plynth baked it
// itself, its strength is exactly 1 and it is one grey. A real half and half mix of a
// white glow looks the same, so an asset cleaned by 0.7.0 or later says so (AssetInfo::trueGlow) and keeps its glow.
void dropMixedGlow(const std::filesystem::path& assetFolder, NativeScene& scene);

}

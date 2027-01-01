#pragma once

#include "plynth/core/Library.h"
#include "plynth/core/catalog/AssetInfo.h"
#include "plynth/core/catalog/MaterialMaps.h"
#include "plynth/core/native/NativeScene.h"

#include <map>
#include <optional>
#include <string>

namespace plynth {

// The numbers that go with the extra maps of a material (glow strength, height, refraction and so on), from the info.json
// of the library material or asset it came from. Empty for a neutral look and when the library does not say.
std::optional<MaterialSurface> nativeSurfaceNumbers(const NativeMaterial& material, const LibraryPaths& library);

// The same for many materials: the info.json of an asset is read once, however many of its materials are asked for.
class SurfaceNumbers {
public:
    explicit SurfaceNumbers(const LibraryPaths& library) : library_(library) {}
    std::optional<MaterialSurface> of(const NativeMaterial& material);

private:
    const LibraryPaths& library_;
    std::map<std::string, AssetInfoRead> assets_;
};

}

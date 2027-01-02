#include "SurfaceNumbers.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/catalog/AssetInfo.h"
#include "plynth/core/catalog/MaterialInfo.h"

#include <cctype>
#include <string>
#include <string_view>

namespace plynth {

namespace {

// A material's name as its slot carries it: letters, digits and underscores only.
std::string slotName(std::string name)
{
    for (char& c : name) {
        if (!std::isalnum(static_cast<unsigned char>(c))) c = '_';
    }
    return name;
}

}

std::optional<MaterialSurface> nativeSurfaceNumbers(const NativeMaterial& material, const LibraryPaths& library)
{
    return SurfaceNumbers(library).of(material);
}

std::optional<MaterialSurface> SurfaceNumbers::of(const NativeMaterial& material)
{
    if (!material.library.empty()) {
        const std::filesystem::path file = library_.materialItems / pathFromUtf8(material.library) / pathFromUtf8(kMaterialInfoFileName);
        const MaterialInfoRead read = readMaterialInfo(file, material.library);
        if (!read.status.ok()) return std::nullopt;
        return read.info.maps.surface;
    }
    // An asset's own material has the key "asset:<asset id>:<material name>".
    constexpr std::string_view prefix = "asset:";
    if (material.key.rfind(prefix, 0) != 0) return std::nullopt;
    const std::size_t split = material.key.find(':', prefix.size());
    if (split == std::string::npos) return std::nullopt;
    const std::string asset = material.key.substr(prefix.size(), split - prefix.size());
    const std::string name = material.key.substr(split + 1);
    auto found = assets_.find(asset);
    if (found == assets_.end()) {
        found = assets_.emplace(asset, readAssetInfo(library_.assetItems / pathFromUtf8(asset) / pathFromUtf8(kAssetInfoFileName), asset)).first;
    }
    const AssetInfoRead& read = found->second;
    if (!read.status.ok()) return std::nullopt;
    for (const AssetMaterial& entry : read.info.materialMaps) {
        if (entry.name == name) return entry.maps.surface;
    }
    // Two materials of one name get an ending on the key, so the slot decides then.
    for (const AssetMaterial& entry : read.info.materialMaps) {
        if (slotName(entry.name) == material.slot) return entry.maps.surface;
    }
    return std::nullopt;
}

}

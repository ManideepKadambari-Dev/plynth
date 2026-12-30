#pragma once

#include "NativeScene.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace plynth {

// How the key of a material that came with a library asset starts: "asset:<asset id>:<material name>".
inline constexpr std::string_view kAssetMaterialPrefix = "asset:";

// True for a material that came with a library asset or was put on a slot of one.
bool isAssetMaterial(const NativeMaterial& material);

// The one place that says which material a face shows. In order: the key the instance names for the submesh, the material a
// part slot stands for (NativeScene::partSlots), the building's own material with the slot's name, and last a material of
// a library asset with that name. So an asset with a material named Glass or Frame never changes the building's own glass
// or frames. Built once for a scene; good until the scene's materials, or the first instance of a mesh, change.
class SceneMaterials {
public:
    static constexpr std::size_t kNone = static_cast<std::size_t>(-1);

    explicit SceneMaterials(const NativeScene& scene);

    // Each answer is an index into NativeScene::materials, or kNone.
    std::size_t withKey(std::string_view key) const;
    std::size_t ofSlot(std::string_view slot) const;
    std::size_t of(const NativeInstance& instance, std::size_t submesh, std::string_view slot) const;
    std::size_t ofInstance(const NativeInstance& instance, const NativeMesh& mesh, std::size_t submesh) const;
    // What the first instance that shows a mesh puts on a submesh; the slot's own material for a mesh nothing shows.
    std::size_t ofMesh(std::size_t mesh, std::size_t submesh) const;

    // True when the material blends with what is behind it. False for kNone.
    bool seesThrough(std::size_t material) const;

private:
    const NativeScene* scene_;
    std::unordered_map<std::string, std::size_t> byKey_;
    std::unordered_map<std::string, std::size_t> bySlot_;
    std::vector<std::size_t> firstInstance_;
};

}

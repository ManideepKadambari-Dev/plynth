#include "plynth/core/native/SceneMaterials.h"

namespace plynth {

bool isAssetMaterial(const NativeMaterial& material)
{
    return material.key.rfind(kAssetMaterialPrefix, 0) == 0;
}

// Notes the materials by key and by slot, the building's own before those of assets.
SceneMaterials::SceneMaterials(const NativeScene& scene) : scene_(&scene), firstInstance_(scene.meshes.size(), kNone)
{
    for (std::size_t i = 0; i < scene.materials.size(); ++i) byKey_.emplace(scene.materials[i].key, i);
    for (const auto& [slot, key] : scene.partSlots) {
        if (const auto found = byKey_.find(key); found != byKey_.end()) bySlot_.emplace(slot, found->second);
    }
    for (const bool ofAsset : {false, true}) {
        for (std::size_t i = 0; i < scene.materials.size(); ++i) {
            if (isAssetMaterial(scene.materials[i]) == ofAsset) bySlot_.emplace(scene.materials[i].slot, i);
        }
    }
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const std::size_t mesh = scene.instances[i].mesh;
        if (mesh < firstInstance_.size() && firstInstance_[mesh] == kNone) firstInstance_[mesh] = i;
    }
}

std::size_t SceneMaterials::withKey(std::string_view key) const
{
    const auto found = byKey_.find(std::string(key));
    return found == byKey_.end() ? kNone : found->second;
}

std::size_t SceneMaterials::ofSlot(std::string_view slot) const
{
    const auto found = bySlot_.find(std::string(slot));
    return found == bySlot_.end() ? kNone : found->second;
}

std::size_t SceneMaterials::of(const NativeInstance& instance, std::size_t submesh, std::string_view slot) const
{
    if (submesh < instance.materials.size() && !instance.materials[submesh].empty()) {
        if (const std::size_t own = withKey(instance.materials[submesh]); own != kNone) return own;
    }
    return ofSlot(slot);
}

std::size_t SceneMaterials::ofInstance(const NativeInstance& instance, const NativeMesh& mesh, std::size_t submesh) const
{
    return of(instance, submesh, submesh < mesh.submeshes.size() ? std::string_view(mesh.submeshes[submesh].slot) : std::string_view());
}

std::size_t SceneMaterials::ofMesh(std::size_t mesh, std::size_t submesh) const
{
    if (mesh >= scene_->meshes.size()) return kNone;
    const NativeMesh& shown = scene_->meshes[mesh];
    if (mesh < firstInstance_.size() && firstInstance_[mesh] < scene_->instances.size()) {
        return ofInstance(scene_->instances[firstInstance_[mesh]], shown, submesh);
    }
    return submesh < shown.submeshes.size() ? ofSlot(shown.submeshes[submesh].slot) : kNone;
}

bool SceneMaterials::seesThrough(std::size_t material) const
{
    return material < scene_->materials.size() && scene_->materials[material].alpha == NativeAlpha::Blend;
}

}

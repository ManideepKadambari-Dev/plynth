#include "ReportFacts.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/SceneMaterials.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <system_error>

namespace plynth {

namespace fs = std::filesystem;

namespace {

constexpr std::array<std::string_view, 5> kShellKinds{"walls", "floor", "ceiling", "slab", "roof"};
constexpr std::array<std::string_view, 5> kApartKinds{"kit", "far", "exterior", "glass", "light"};

bool oneOf(const std::array<std::string_view, 5>& kinds, const std::string& kind)
{
    return std::find(kinds.begin(), kinds.end(), kind) != kinds.end();
}

// Says whether an object belongs to the building alone: not to the shared library, the kit or the far version.
bool isOwn(const NativeScene& scene, const NativeInstance& instance)
{
    return instance.mesh < scene.meshes.size() && !instance.library && instance.kind != "kit" && instance.group != "far";
}

// The materials of a scene by key.
std::map<std::string, const NativeMaterial*> materialsByKey(const NativeScene& scene)
{
    std::map<std::string, const NativeMaterial*> out;
    for (const NativeMaterial& m : scene.materials) out.emplace(m.key, &m);
    return out;
}

}

std::vector<ExportMeshOutput> exportedMeshes(const NativeScene& scene, const std::vector<std::size_t>& instances)
{
    const SceneMaterials shown(scene);
    std::vector<ExportMeshOutput> out;
    std::set<std::size_t> done;
    for (const std::size_t i : instances) {
        if (i >= scene.instances.size()) continue;
        const NativeInstance& instance = scene.instances[i];
        if (instance.mesh >= scene.meshes.size() || !done.insert(instance.mesh).second) continue;
        const NativeMesh& mesh = scene.meshes[instance.mesh];
        if (mesh.name.empty()) continue;
        ExportMeshOutput entry;
        entry.name = mesh.name;
        entry.slotCount = static_cast<int>(mesh.submeshes.size());
        entry.triangles = meshTriangles(mesh);
        entry.translucent = mesh.translucent;
        for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
            entry.slotNames.push_back(mesh.submeshes[s].slot);
            entry.translucent = entry.translucent || shown.seesThrough(shown.ofInstance(instance, mesh, s));
        }
        entry.hash = mesh.hash;
        // A plain file holds no collision.
        entry.collision = "none";
        if (instance.group == "shell_inside") entry.zone = "inside";
        if (instance.group == "shell_outside") entry.zone = "outside";
        out.push_back(std::move(entry));
    }
    return out;
}

long long collisionShapeCount(const NativeScene& scene)
{
    long long count = 0;
    std::set<std::size_t> done;
    for (const NativeInstance& instance : scene.instances) {
        if (!isOwn(scene, instance) || !done.insert(instance.mesh).second) continue;
        const NativeMesh& mesh = scene.meshes[instance.mesh];
        if (mesh.collision == AssemblyCollision::None) continue;
        count += mesh.collision == AssemblyCollision::Box || mesh.hulls.empty() ? 1 : static_cast<long long>(mesh.hulls.size());
    }
    return count;
}

std::vector<std::string> partsWithoutCollision(const NativeScene& scene)
{
    std::set<std::string> names;
    for (const NativeInstance& instance : scene.instances) {
        if (!isOwn(scene, instance) || oneOf(kShellKinds, instance.kind) || oneOf(kApartKinds, instance.kind)) continue;
        const NativeMesh& mesh = scene.meshes[instance.mesh];
        if (mesh.collision == AssemblyCollision::None && !mesh.name.empty()) names.insert(mesh.name);
    }
    return {names.begin(), names.end()};
}

std::vector<ExportPartsAsset> placedAssets(const NativeScene& scene, const BuildPlan* plan)
{
    std::map<std::pair<Id, std::string>, std::vector<std::string>> hidden;
    // The library material put on each slot of the asset, by the asset's own name of the slot.
    std::map<std::pair<Id, std::string>, std::map<std::string, std::string>> looks;
    const auto note = [&](const Id& id, const std::string& asset, const std::vector<std::string>& parts, const std::vector<ItemMaterialBuild>& chosen) {
        hidden[{id, asset}] = parts;
        for (const ItemMaterialBuild& m : chosen) {
            if (!m.material.empty()) looks[{id, asset}][m.slot] = m.material;
        }
    };
    if (plan) {
        for (const FloorBuild& floor : plan->floors) {
            for (const ItemBuild& item : floor.items) note(item.id, item.asset, item.hiddenParts, item.materials);
            for (const StairBuild& stair : floor.stairs) {
                if (stair.asset) note(stair.id, stair.asset->id, stair.asset->hiddenParts, stair.asset->materials);
            }
        }
        for (const std::vector<PartAssetPlacement>& floor : plan->partAssets) {
            for (const PartAssetPlacement& part : floor) note(part.part, part.build.asset, part.hiddenParts, part.materials);
        }
    }
    const std::map<std::string, const NativeMaterial*> materials = materialsByKey(scene);
    std::map<std::pair<std::string, std::string>, ExportPartsAsset> found;
    for (const NativeInstance& instance : scene.instances) {
        if (!instance.library || instance.mesh >= scene.meshes.size()) continue;
        ExportPartsAsset& entry = found[{instance.library->asset, instance.library->variant}];
        entry.asset = instance.library->asset;
        entry.variant = instance.library->variant;
        if (entry.hiddenParts.empty() && !entry.variant.empty()) {
            if (const auto look = hidden.find({instance.id, entry.asset}); look != hidden.end()) entry.hiddenParts = look->second;
        }
        if (const auto look = looks.find({instance.id, entry.asset}); look != looks.end()) {
            entry.materials = look->second;
            continue;
        }
        const std::vector<NativeSubmesh>& submeshes = scene.meshes[instance.mesh].submeshes;
        for (std::size_t s = 0; s < submeshes.size() && s < instance.materials.size(); ++s) {
            const auto material = materials.find(instance.materials[s]);
            if (material != materials.end() && !material->second->library.empty()) entry.materials[submeshes[s].slot] = material->second->library;
        }
    }
    std::vector<ExportPartsAsset> out;
    for (auto& [key, entry] : found) out.push_back(std::move(entry));
    return out;
}

long long placedMeshCount(const NativeScene& scene, const std::set<std::string>& names)
{
    std::set<std::size_t> placed;
    for (const NativeInstance& instance : scene.instances) {
        if (instance.mesh < scene.meshes.size() && names.count(scene.meshes[instance.mesh].name) != 0) placed.insert(instance.mesh);
    }
    return static_cast<long long>(placed.size());
}

FileMarks fileMarks(const fs::path& folder)
{
    FileMarks marks;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code one;
        const std::uintmax_t size = fs::file_size(it->path(), one);
        if (one) continue;
        const auto time = fs::last_write_time(it->path(), one);
        if (one) continue;
        marks[pathToUtf8(it->path().filename())] = {size, static_cast<long long>(time.time_since_epoch().count())};
    }
    return marks;
}

int markReusedTextures(ExportBudgetReport& budget, const FileMarks& before, const fs::path& folder, const fs::path& newFolder)
{
    const FileMarks now = fileMarks(folder);
    int count = 0;
    for (ExportTextureOutput& texture : budget.textures) {
        const auto was = before.find(texture.file);
        const auto is = now.find(texture.file);
        std::error_code ec;
        const bool replaced = !newFolder.empty() && fs::exists(newFolder / pathFromUtf8(texture.file), ec);
        texture.reused = was != before.end() && is != now.end() && was->second == is->second && !replaced;
        count += texture.reused ? 1 : 0;
    }
    return count;
}

}

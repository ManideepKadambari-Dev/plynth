#include "plynth/core/native/NativeBudget.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/SceneMaterials.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>

namespace plynth {

namespace fs = std::filesystem;

namespace {

std::string baseName(const std::string& path)
{
    const std::size_t cut = path.find_last_of("/\\");
    return cut == std::string::npos ? path : path.substr(cut + 1);
}

long long fileSize(const fs::path& file)
{
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    return ec ? 0 : static_cast<long long>(size);
}

// The pictures one placement shows: hash to memory.
void addPictures(const NativeScene& scene, const SceneMaterials& shown, const NativeInstance& instance, std::map<std::string, long long>& pictures)
{
    const NativeMesh& mesh = scene.meshes[instance.mesh];
    for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
        const std::size_t material = shown.ofInstance(instance, mesh, s);
        if (material == SceneMaterials::kNone) continue;
        for (const LibraryTexture& t : scene.materials[material].textures) {
            pictures[t.hash] = textureMemoryBytes(static_cast<long long>(t.width) * t.height);
        }
    }
}

}

// Measures the export.
ExportBudgetReport measureNativeBudget(const NativeBudgetInput& input)
{
    const NativeScene& scene = *input.scene;
    ExportBudgetReport report;
    report.budget = input.budget;
    report.target = input.target;
    for (const NativeMaterial& m : scene.materials) {
        if (isAssetMaterial(m)) {
            ++report.furnitureMaterials;
        } else {
            ++report.materials;
            report.materialNames.push_back(m.key);
        }
    }
    std::sort(report.materialNames.begin(), report.materialNames.end());

    std::vector<int> uses(scene.meshes.size(), 0);
    for (const NativeInstance& inst : scene.instances) {
        if (inst.mesh < scene.meshes.size() && inst.group != "far") ++uses[inst.mesh];
    }
    for (std::size_t m = 0; m < scene.meshes.size(); ++m) {
        if (uses[m] == 0) continue;
        const NativeMesh& mesh = scene.meshes[m];
        const int slots = static_cast<int>(mesh.submeshes.size());
        report.slotCount += slots;
        if (slots > report.maxMeshSlots) {
            report.maxMeshSlots = slots;
            report.maxSlotsMesh = mesh.name;
        }
        report.uniqueTriangles += meshTriangles(mesh);
        report.drawnTriangles += meshTriangles(mesh) * uses[m];
        if (uses[m] >= 2) {
            ++report.instanceMeshes;
            report.placements += uses[m];
        }
    }

    // The pictures of the export.
    std::set<std::string> done;
    for (const NativeMaterial& m : scene.materials) {
        for (const LibraryTexture& t : m.textures) {
            if (!done.insert(t.hash).second) continue;
            ExportTextureOutput out;
            const auto file = input.textureFile.find(t.hash);
            out.file = baseName(file != input.textureFile.end() ? file->second : pathToUtf8(t.file));
            out.width = t.width;
            out.height = t.height;
            out.sourceWidth = t.width;
            out.sourceHeight = t.height;
            if (const auto source = input.textureSources.find(t.hash); source != input.textureSources.end()) {
                if (source->second.width > 0 && source->second.height > 0) {
                    out.sourceWidth = source->second.width;
                    out.sourceHeight = source->second.height;
                }
                out.partKind = source->second.partKind;
            } else if (const auto kind = input.partKindOfMaterial.find(m.key); kind != input.partKindOfMaterial.end()) {
                out.partKind = kind->second;
            }
            out.bytes = fileSize(t.file);
            out.memory = textureMemoryBytes(static_cast<long long>(t.width) * t.height);
            out.hash = t.hash;
            const auto packed = input.ormSourcePixels.find(t.hash);
            if (packed != input.ormSourcePixels.end()) {
                out.packed = {"occlusion", "roughness", "metallic"};
                out.packedSourcePixels = packed->second;
            }
            report.textureBytes += out.bytes;
            report.textures.push_back(std::move(out));
        }
    }
    std::sort(report.textures.begin(), report.textures.end(), [](const ExportTextureOutput& a, const ExportTextureOutput& b) { return a.file < b.file; });
    report.ormSavedBytes = input.ormSavedBytes;

    // Library items: every placement of one asset.
    std::map<std::string, ExportItemOutput> items;
    std::map<std::string, std::set<std::size_t>> itemMeshes;
    for (const NativeInstance& inst : scene.instances) {
        if (!inst.library || inst.mesh >= scene.meshes.size()) continue;
        const std::string name = inst.library->asset;
        ExportItemOutput& item = items[name];
        item.name = name;
        item.kind = "asset";
        item.placed += 1;
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        item.triangles = meshTriangles(mesh);
        itemMeshes[name].insert(inst.mesh);
        double largest = 0.0;
        for (int axis = 0; axis < 3; ++axis) {
            const float lo = axis == 0 ? mesh.boundsMin.x : (axis == 1 ? mesh.boundsMin.y : mesh.boundsMin.z);
            const float hi = axis == 0 ? mesh.boundsMax.x : (axis == 1 ? mesh.boundsMax.y : mesh.boundsMax.z);
            const double scale = std::sqrt(inst.transform[static_cast<std::size_t>(axis)] * inst.transform[static_cast<std::size_t>(axis)] +
                                           inst.transform[static_cast<std::size_t>(4 + axis)] * inst.transform[static_cast<std::size_t>(4 + axis)] +
                                           inst.transform[static_cast<std::size_t>(8 + axis)] * inst.transform[static_cast<std::size_t>(8 + axis)]);
            largest = std::max(largest, (static_cast<double>(hi) - lo) * scale);
        }
        item.smallItem = largest <= kSmallItemSize;
    }
    for (auto& [name, item] : items) {
        item.instanced = item.placed >= 2;
        report.items.push_back(item);
    }
    std::stable_sort(report.items.begin(), report.items.end(), [](const ExportItemOutput& a, const ExportItemOutput& b) {
        if (a.triangles != b.triangles) return a.triangles > b.triangles;
        return a.name < b.name;
    });

    // The cost for an engine, for the building and each floor.
    PerformanceReport perf;
    perf.measured = true;
    struct Row {
        PerformanceCounts counts;
        std::map<std::string, long long> pictures;
    };
    std::map<Id, Row> rows;
    Row all;
    const SceneMaterials shown(scene);
    const auto count = [&](Row& row, const NativeInstance& inst) {
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        row.counts.meshes += 1;
        row.counts.triangles += meshTriangles(mesh);
        row.counts.drawCalls += std::max<long long>(1, static_cast<long long>(mesh.submeshes.size()));
        addPictures(scene, shown, inst, row.pictures);
    };
    std::set<Id> known;
    for (const PerformanceFloorName& f : input.floors) known.insert(f.id);
    for (const NativeInstance& inst : scene.instances) {
        if (inst.mesh >= scene.meshes.size() || inst.group == "far") continue;
        count(all, inst);
        count(rows[known.count(inst.floor) != 0 ? inst.floor : Id()], inst);
    }
    for (const AssemblyComponent& c : scene.others) {
        if (c.kind != AssemblyComponentKind::Light) continue;
        all.counts.lights += 1;
        all.counts.shadowLights += c.castShadows ? 1 : 0;
    }
    const auto finish = [](Row& row) {
        row.counts.textures = static_cast<int>(row.pictures.size());
        for (const auto& [hash, memory] : row.pictures) row.counts.textureMemory += memory;
    };
    finish(all);
    perf.building = all.counts;
    for (const PerformanceFloorName& f : input.floors) {
        Row& row = rows[f.id];
        finish(row);
        perf.floors.push_back({f.id, f.name, row.counts});
    }
    if (const auto outside = rows.find(Id()); outside != rows.end() && outside->second.counts.meshes > 0) {
        finish(outside->second);
        perf.floors.push_back({Id(), "Not on one floor", outside->second.counts});
    }
    report.performance = perf;
    return report;
}

// The weight of the export.
ExportWeight measureNativeWeight(const NativeBudgetInput& input, const ExportBudgetReport& budget)
{
    const NativeScene& scene = *input.scene;
    ExportWeight weight;
    std::set<std::size_t> placedMeshes;
    long long placed = 0;
    long long slotsPlaced = 0;
    long long drawn = 0;
    for (const NativeInstance& inst : scene.instances) {
        if (inst.mesh >= scene.meshes.size() || inst.group == "far") continue;
        ++placed;
        placedMeshes.insert(inst.mesh);
        slotsPlaced += static_cast<long long>(scene.meshes[inst.mesh].submeshes.size());
        drawn += meshTriangles(scene.meshes[inst.mesh]);
    }
    long long unique = 0;
    for (const std::size_t m : placedMeshes) unique += meshTriangles(scene.meshes[m]);
    weight.after.meshes = static_cast<int>(placedMeshes.size());
    weight.after.objects = static_cast<int>(placed);
    weight.after.storedTriangles = unique;
    weight.after.materialSlots = static_cast<int>(slotsPlaced);
    weight.after.textures = static_cast<int>(budget.textures.size());
    weight.after.textureBytes = budget.textureBytes;
    for (const ExportTextureOutput& t : budget.textures) weight.after.textureMemory += t.memory;
    weight.before = weight.after;
    weight.before.meshes = static_cast<int>(placed);
    weight.before.storedTriangles = drawn;
    // Each packed picture stood for up to three separate ones.
    long long separate = 0;
    long long separateMemory = 0;
    for (const ExportTextureOutput& t : budget.textures) {
        if (t.packed.empty()) continue;
        separate += static_cast<long long>(t.packed.size());
        separateMemory += textureMemoryBytes(t.packedSourcePixels);
        weight.before.textureMemory -= t.memory;
    }
    weight.before.textures += static_cast<int>(separate) - input.packedOrm;
    weight.before.textureMemory += separateMemory;
    weight.cuts.sharedMeshes = static_cast<int>(placed - static_cast<long long>(placedMeshes.size()));
    weight.cuts.packedOrm = input.packedOrm;
    return weight;
}

}

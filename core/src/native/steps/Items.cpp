#include "AssetPlacement.h"
#include "StepKit.h"
#include "StepSupport.h"

#include "../ConvertSupport.h"
#include "../KeptWork.h"
#include "../UvFix.h"
#include "plynth/core/Build.h"
#include "plynth/core/Export.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/LibraryGlb.h"
#include "plynth/core/native/SceneMaterials.h"

#include <cctype>
#include <map>
#include <optional>
#include <set>
#include <oneapi/tbb/parallel_for.h>

namespace plynth {

namespace nativesteps {

namespace {

constexpr double kDegrees = 57.295779513082320876;
constexpr std::string_view kLibraryLook = "library:";

LibraryAssetVariant variantOf(const AssetPlacement& placement)
{
    LibraryAssetVariant variant;
    variant.hiddenParts = placement.hiddenParts;
    std::sort(variant.hiddenParts.begin(), variant.hiddenParts.end());
    for (const ItemMaterialBuild& m : placement.materials) {
        if (!m.material.empty()) variant.materials.push_back({m.slot, m.material});
    }
    std::sort(variant.materials.begin(), variant.materials.end());
    return variant;
}

// "chair_oak" gives "ChairOak", the start of the names of an asset's slots.
std::string pascalOf(const std::string& text)
{
    std::string out;
    bool upper = true;
    for (const char c : text) {
        if (!std::isalnum(static_cast<unsigned char>(c))) {
            upper = true;
            continue;
        }
        out.push_back(upper ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c);
        upper = false;
    }
    return out.empty() ? std::string("Asset") : out;
}

// The slot name of an asset's material in the building: "<Asset>_<material>" with letters, digits and "_" only.
std::string slotNameOf(const std::string& asset, const std::string& slot)
{
    std::string out = pascalOf(asset) + "_";
    const std::size_t start = out.size();
    // One character, not one byte, becomes one underscore.
    for (const char c : slot) {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (byte >= 0x80 && byte < 0xC0) continue;
        out.push_back(byte < 0x80 && std::isalnum(byte) ? c : '_');
    }
    return out.size() == start ? out + "Material" : out;
}

bool sameWord(const std::string& a, const std::string& b)
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

// Adds a material of an asset to the scene under a key that names the asset, and gives its place in the scene.
std::size_t mergeMaterial(NativeScene& scene, const NativeMaterial& material, const std::string& asset)
{
    std::string key = std::string(kAssetMaterialPrefix) + asset + ":" + (material.key.empty() ? material.slot : material.key);
    for (int attempt = 0; attempt < 2; ++attempt) {
        const auto found = std::find_if(scene.materials.begin(), scene.materials.end(), [&](const NativeMaterial& m) { return m.key == key; });
        if (found == scene.materials.end()) break;
        if (found->hash == material.hash) return static_cast<std::size_t>(found - scene.materials.begin());
        key += "_" + material.hash.substr(0, 6);
    }
    NativeMaterial copy = material;
    copy.key = key;
    const std::string wanted = slotNameOf(asset, material.slot.empty() ? material.key : material.slot);
    // Engines read slot names without their case, so two materials of an asset never share one.
    const auto taken = [&](const std::string& name) {
        return std::any_of(scene.materials.begin(), scene.materials.end(), [&](const NativeMaterial& m) { return sameWord(m.slot, name); });
    };
    copy.slot = wanted;
    for (int n = 2; taken(copy.slot); ++n) copy.slot = wanted + "_" + std::to_string(n);
    scene.materials.push_back(std::move(copy));
    return scene.materials.size() - 1;
}

}

NativeMatrix multiply(const NativeMatrix& a, const NativeMatrix& b)
{
    NativeMatrix r{};
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            double sum = 0.0;
            for (int k = 0; k < 4; ++k) sum += a[static_cast<std::size_t>(k * 4 + row)] * b[static_cast<std::size_t>(c * 4 + k)];
            r[static_cast<std::size_t>(c * 4 + row)] = sum;
        }
    }
    return r;
}

NativeMatrix placementMatrix(Vec3 location, double rx, double ry, double rz, Vec3 scale)
{
    AssemblyTransform t;
    t.location = location;
    t.rotation = Vec3{rx * kDegrees, ry * kDegrees, rz * kDegrees};
    t.scale = scale;
    return nativeMatrix(t);
}

// Reads an asset (and converts it first when it has no asset.glb) once per variant.
class AssetPlacer::Cache {
public:
    Cache(NativeBuildContext& context, std::string_view step, bool quiet) : context_(context), step_(step), quiet_(quiet), sourceHashes_(hashFile(context, step)) {}

    // Where the hashes of the assets' source files are kept between builds, one file for each step that places assets.
    static std::filesystem::path hashFile(const NativeBuildContext& context, std::string_view step)
    {
        if (context.input->projectFolder.empty()) return {};
        return buildFolder(context.input->projectFolder) / pathFromUtf8(kExportWorkFolder) / pathFromUtf8("sources_" + std::string(step) + ".bin");
    }

    // The hash of an asset's source file, worked out once for as long as the file stays the same.
    std::string sourceHash(const std::filesystem::path& file)
    {
        const std::string name = pathToUtf8(file);
        const std::string mark = keptwork::markText(keptwork::markOf(file));
        if (const auto known = sourceHashes_.find(name, mark); known && known->is_string()) return known->get<std::string>();
        const std::string hash = convert::fileHash16(file);
        if (!hash.empty()) sourceHashes_.put(name, mark, hash);
        return hash;
    }

    // True for an asset.glb that is older than its source, was made by an older converter, or was made from another source
    // (its hash differs).
    bool isStale(const LibraryPaths& library, const std::string& asset)
    {
        const AssetGlbState state = assetGlbState(library, asset);
        if (state != AssetGlbState::Current) return state == AssetGlbState::Stale;
        const std::filesystem::path folder = library.assetItems / pathFromUtf8(asset);
        const AssetGlbManifestRead manifest = readAssetGlbManifest(folder);
        if (!manifest.status.ok()) return true;
        const std::string now = sourceHash(folder / pathFromUtf8(manifest.manifest.sourceFile));
        return !now.empty() && now != manifest.manifest.sourceHash;
    }

    // Converts a stale asset again, once for the build. When that cannot be done the old file is used and a warning says so.
    void refreshStaleGlb(const LibraryPaths& library, const AssetPlacement& placement)
    {
        if (!checked_.insert(placement.asset).second || !isStale(library, placement.asset)) return;
        refresh(library, placement);
    }

    void refresh(const LibraryPaths& library, const AssetPlacement& placement)
    {
        const AssetConvertOutcome converted = convertAssetToGlb(library, placement.asset, context_.input->blender, context_.stop);
        if (!converted.status.ok()) staleProblem(placement, converted.status);
    }

    // Says that a stale asset could not be converted again.
    void staleProblem(const AssetPlacement& placement, const Status& status)
    {
        addProblem(context_, "asset_glb_stale", BuildSeverity::Warning,
                   "The asset " + placement.asset + " changed since asset.glb was made and could not be converted again, so the old file is used: " +
                       status.message,
                   placement.floor, placement.id, step_);
    }

    // What came of reading an asset with a variant: its scene, or the code and message of why it could not be read.
    struct Loaded {
        std::optional<NativeScene> scene;
        std::string code;
        std::string message;
    };

    // The asset with the variant, read the first time it is asked for. A failure is reported then, unless the cache is quiet.
    const Loaded& get(const AssetPlacement& placement)
    {
        const LibraryAssetVariant variant = variantOf(placement);
        const std::string key = keyOf(placement.asset, variant);
        if (const auto it = cache_.find(key); it != cache_.end()) return it->second;
        Loaded& loaded = cache_[key];
        if (!context_.input->library) {
            loaded.code = "asset_load_failed";
            loaded.message = "The asset " + placement.asset + " could not be read: there is no library.";
        } else {
            load(placement, variant, loaded);
        }
        if (!loaded.scene && !quiet_) {
            addProblem(context_, loaded.code, BuildSeverity::Error, loaded.message, placement.floor, placement.id, step_);
        }
        return loaded;
    }

    // Reads every distinct asset and variant of the placements at once, on all cores, before they are placed one by
    // one. An asset that fails here is read again later, so its problem is reported in order as before.
    void prefetch(const std::vector<AssetPlacement>& placements)
    {
        if (!context_.input->library) return;
        struct Job {
            std::string key;
            std::string asset;
            LibraryAssetVariant variant;
            GlbRead read;
        };
        std::vector<Job> jobs;
        std::set<std::string> seen;
        for (const AssetPlacement& p : placements) {
            LibraryAssetVariant variant = variantOf(p);
            std::string key = keyOf(p.asset, variant);
            if (cache_.count(key) == 0 && seen.insert(key).second) jobs.push_back({std::move(key), p.asset, std::move(variant), {}});
        }
        const LibraryPaths& library = *context_.input->library;
        // Missing and stale assets are converted before anything is read, a few at once. The checks read whole source files,
        // so they run side by side too.
        std::vector<const AssetPlacement*> fresh;
        for (const AssetPlacement& p : placements) {
            if (checked_.insert(p.asset).second) fresh.push_back(&p);
        }
        enum class Need : char { None, Missing, Stale };
        std::vector<Need> need(fresh.size(), Need::None);
        tbb::parallel_for(std::size_t(0), fresh.size(), [&](std::size_t i) {
            if (assetGlbState(library, fresh[i]->asset) == AssetGlbState::Missing) need[i] = Need::Missing;
            else if (isStale(library, fresh[i]->asset)) need[i] = Need::Stale;
        });
        sourceHashes_.save();
        std::vector<std::string> ids;
        std::vector<std::size_t> from;
        for (std::size_t i = 0; i < fresh.size(); ++i) {
            if (need[i] == Need::None) continue;
            ids.push_back(fresh[i]->asset);
            from.push_back(i);
        }
        if (!ids.empty()) {
            if (context_.input->onAssetsConverted) context_.input->onAssetsConverted(0, static_cast<int>(ids.size()));
            const std::vector<AssetConvertOutcome> made =
                convertAssetsToGlb(library, ids, context_.input->blender, context_.input->onAssetsConverted, context_.stop);
            for (std::size_t k = 0; k < made.size(); ++k) {
                if (made[k].status.ok()) continue;
                if (need[from[k]] == Need::Missing) notConverted_[ids[k]] = made[k].status;
                else staleProblem(*fresh[from[k]], made[k].status);
            }
        }
        tbb::parallel_for(std::size_t(0), jobs.size(), [&](std::size_t i) {
            jobs[i].read = readLibraryAsset(library, jobs[i].asset, jobs[i].variant);
            if (jobs[i].read.status.ok()) repairUvs(jobs[i].read.scene);
        });
        for (Job& job : jobs) {
            if (job.read.status.ok()) cache_[job.key].scene = std::move(job.read.scene);
        }
    }

    // The nodes of the asset with their slots named and their materials added to the scene. Empty when it cannot be read.
    std::vector<AssetNode> nodes(const AssetPlacement& placement)
    {
        const Loaded& loaded = get(placement);
        if (!loaded.scene) return {};
        std::vector<AssetNode> out = named(placement, *loaded.scene, [&](std::size_t mesh) { return loaded.scene->meshes[mesh]; });
        tbb::parallel_for(std::size_t(0), out.size(), [&](std::size_t i) { setMeshHash(out[i].mesh); });
        return out;
    }

    // Names the nodes of an asset and their slots. meshOf gives the mesh of a node, a copy or the asset's own.
    template <typename MeshOf>
    std::vector<AssetNode> named(const AssetPlacement& placement, const NativeScene& asset, const MeshOf& meshOf)
    {
        const std::string variantName = libraryVariantName(variantOf(placement));
        std::vector<AssetNode> out;
        for (std::size_t n = 0; n < asset.instances.size(); ++n) {
            const NativeInstance& node = asset.instances[n];
            if (node.mesh >= asset.meshes.size()) continue;
            AssetNode made;
            made.part = node.object.empty() ? std::to_string(n + 1) : node.object;
            made.transform = node.transform;
            made.mesh = meshOf(node.mesh);
            const bool swapped = nameSlots(placement, asset, node, made);
            made.mesh.name = "SM_" + convert::partName(placement.asset + "_" + made.part);
            if (swapped) made.mesh.name += "_" + variantName;
            if (placement.walkThrough && (made.mesh.collision != AssemblyCollision::None || !made.mesh.hulls.empty())) {
                made.mesh.collision = AssemblyCollision::None;
                made.mesh.hulls.clear();
                made.mesh.name += "_open";
            }
            out.push_back(std::move(made));
        }
        return out;
    }

    // One node of an asset that is already in the scene.
    struct Shared {
        std::string part;
        NativeMatrix transform = kNativeIdentity;
        std::size_t mesh = 0;
        std::vector<std::string> materials;
    };

    // The nodes of the asset as meshes of the scene, added the first time a variant is placed.
    const std::vector<Shared>& shared(const AssetPlacement& placement)
    {
        const std::string key = sharedKeyOf(placement);
        if (const auto it = shared_.find(key); it != shared_.end()) return it->second;
        return share(key, nodes(placement));
    }

    // Adds the nodes of an asset to the scene, for every placement with this key.
    const std::vector<Shared>& share(const std::string& key, std::vector<AssetNode> nodes)
    {
        std::vector<Shared>& list = shared_[key];
        for (AssetNode& node : nodes) {
            // Two parts of one name with different meshes keep apart, since an engine names a mesh asset by it.
            const std::string wanted = node.mesh.name;
            const auto taken = [&] {
                return std::any_of(context_.scene.meshes.begin(), context_.scene.meshes.end(),
                                   [&](const NativeMesh& m) { return m.name == node.mesh.name && m.hash != node.mesh.hash; });
            };
            for (int n = 2; taken(); ++n) node.mesh.name = wanted + "_" + std::to_string(n);
            const std::size_t index = addSceneMesh(context_.scene, std::move(node.mesh));
            list.push_back({std::move(node.part), node.transform, index, std::move(node.materials)});
        }
        return list;
    }

    // Puts the meshes of all the placements' assets into the scene in the order they are first placed, with their hashes
    // worked out together. The assets' own meshes move there, so they are not held twice; nothing but place may be asked after.
    void shareAll(const std::vector<AssetPlacement>& placements)
    {
        struct Waiting {
            std::string key;
            std::vector<AssetNode> nodes;
        };
        // How often each asset's meshes are needed: once for each way it is placed.
        std::map<std::string, int> ways;
        std::set<std::string> counted;
        for (const AssetPlacement& p : placements) {
            if (shared_.count(sharedKeyOf(p)) == 0 && counted.insert(sharedKeyOf(p)).second) ++ways[keyOf(p.asset, variantOf(p))];
        }
        std::vector<Waiting> waiting;
        std::set<std::string> taken;
        for (const AssetPlacement& p : placements) {
            if (context_.stop.stop_requested()) return;
            const std::string key = sharedKeyOf(p);
            if (!get(p).scene || shared_.count(key) != 0 || !taken.insert(key).second) continue;
            const std::string assetKey = keyOf(p.asset, variantOf(p));
            NativeScene& asset = *cache_[assetKey].scene;
            std::vector<int> users(asset.meshes.size(), 0);
            for (const NativeInstance& node : asset.instances) {
                if (node.mesh < users.size()) ++users[node.mesh];
            }
            const bool lastWay = --ways[assetKey] == 0;
            const auto meshOf = [&](std::size_t mesh) -> NativeMesh {
                if (lastWay && --users[mesh] == 0) return std::move(asset.meshes[mesh]);
                return asset.meshes[mesh];
            };
            waiting.push_back({key, named(p, asset, meshOf)});
        }
        std::vector<NativeMesh*> meshes;
        for (Waiting& w : waiting) {
            for (AssetNode& node : w.nodes) meshes.push_back(&node.mesh);
        }
        tbb::parallel_for(std::size_t(0), meshes.size(), [&](std::size_t i) { setMeshHash(*meshes[i]); });
        for (Waiting& w : waiting) share(w.key, std::move(w.nodes));
    }

    NativeBuildContext& context() { return context_; }

private:
    // One key for the placements that show the same meshes.
    static std::string sharedKeyOf(const AssetPlacement& placement)
    {
        return keyOf(placement.asset, variantOf(placement)) + (placement.walkThrough ? "|open" : "");
    }

    static std::string keyOf(const std::string& asset, const LibraryAssetVariant& variant)
    {
        return asset + "|" + libraryVariantName(variant);
    }

    void load(const AssetPlacement& placement, const LibraryAssetVariant& variant, Loaded& loaded)
    {
        const LibraryPaths& library = *context_.input->library;
        refreshStaleGlb(library, placement);
        GlbRead read = readLibraryAsset(library, placement.asset, variant);
        if (read.status.code == ErrorCode::NotFound && assetGlbState(library, placement.asset) == AssetGlbState::Missing) {
            // One that already failed in this build is not tried twice.
            const auto failed = notConverted_.find(placement.asset);
            const Status converted = failed != notConverted_.end() ? failed->second
                                                                   : convertAssetToGlb(library, placement.asset, context_.input->blender, context_.stop).status;
            if (!converted.ok()) {
                loaded.code = "asset_not_converted";
                loaded.message = "The asset " + placement.asset + " has no asset.glb yet and could not be converted: " + converted.message;
                return;
            }
            read = readLibraryAsset(library, placement.asset, variant);
        }
        if (!read.status.ok() && !variant.materials.empty()) {
            // A material that cannot be read leaves the asset its own.
            LibraryAssetVariant own = variant;
            own.materials.clear();
            GlbRead plain = readLibraryAsset(library, placement.asset, own);
            if (plain.status.ok()) {
                addProblem(context_, "material_failed", BuildSeverity::Warning,
                           "A material chosen for the asset " + placement.asset + " could not be loaded, so it keeps its own: " + read.status.message,
                           placement.floor, placement.id, step_);
                read = std::move(plain);
            }
        }
        if (!read.status.ok()) {
            loaded.code = "asset_load_failed";
            loaded.message = "The asset " + placement.asset + " could not be read: " + read.status.message;
            return;
        }
        repairUvs(read.scene);
        loaded.scene = std::move(read.scene);
    }

    // An asset converted before UVs were repaired at conversion is repaired here.
    static void repairUvs(NativeScene& scene)
    {
        tbb::parallel_for(std::size_t(0), scene.meshes.size(), [&](std::size_t i) { nativeuv::fixMeshUvs(scene.meshes[i]); });
    }

    // Puts the asset's name in front of every slot of a node and adds the materials they show to the scene. A slot with a
    // library material on it is named by that material, so the variant's mesh is one of its own in an engine too. True when
    // the node has such a slot.
    bool nameSlots(const AssetPlacement& placement, const NativeScene& asset, const NativeInstance& node, AssetNode& made)
    {
        bool swapped = false;
        bool clear = false;
        std::map<std::string, std::string> keyOfSlot;
        for (std::size_t s = 0; s < made.mesh.submeshes.size(); ++s) {
            NativeSubmesh& submesh = made.mesh.submeshes[s];
            const NativeMaterial* shown = nullptr;
            const bool named = s < node.materials.size() && !node.materials[s].empty();
            for (const NativeMaterial& m : asset.materials) {
                if (named ? m.key == node.materials[s] : m.slot == submesh.slot) {
                    shown = &m;
                    break;
                }
            }
            if (!shown) {
                submesh.slot = slotNameOf(placement.asset, submesh.slot);
                continue;
            }
            NativeMaterial look = *shown;
            if (look.key.rfind(kLibraryLook, 0) == 0) {
                swapped = true;
                look.slot = look.library;
                for (const ItemMaterialBuild& m : placement.materials) {
                    if (m.material == look.library && !m.buildSlot.empty()) look.slot = m.buildSlot;
                }
            }
            const NativeMaterial& merged = context_.scene.materials[mergeMaterial(context_.scene, look, placement.asset)];
            clear = clear || merged.alpha == NativeAlpha::Blend;
            submesh.slot = merged.slot;
            keyOfSlot[merged.slot] = merged.key;
        }
        // Slots that now show one material are one slot.
        std::set<std::string> distinct;
        for (const NativeSubmesh& submesh : made.mesh.submeshes) distinct.insert(submesh.slot);
        if (distinct.size() < made.mesh.submeshes.size()) nativekit::rebuildSubmeshes(made.mesh, nativekit::triangleSlots(made.mesh));
        if (swapped) made.mesh.translucent = clear;
        for (const NativeSubmesh& submesh : made.mesh.submeshes) {
            const auto found = keyOfSlot.find(submesh.slot);
            made.materials.push_back(found == keyOfSlot.end() ? std::string() : found->second);
        }
        return swapped;
    }

    NativeBuildContext& context_;
    std::string step_;
    bool quiet_;
    keptwork::Records sourceHashes_;
    std::map<std::string, Loaded> cache_;
    std::map<std::string, std::vector<Shared>> shared_;
    std::set<std::string> checked_;
    std::map<std::string, Status> notConverted_; // assets with no asset.glb whose conversion failed in this build
};

AssetPlacer::AssetPlacer(NativeBuildContext& context, std::string_view step, bool quiet) : cache_(std::make_unique<Cache>(context, step, quiet)) {}

AssetPlacer::~AssetPlacer() = default;

void AssetPlacer::prefetch(const std::vector<AssetPlacement>& placements)
{
    cache_->prefetch(placements);
}

void AssetPlacer::shareAll(const std::vector<AssetPlacement>& placements)
{
    cache_->shareAll(placements);
}

std::string AssetPlacer::problemOf(const AssetPlacement& placement)
{
    const Cache::Loaded& loaded = cache_->get(placement);
    return loaded.scene ? std::string() : loaded.message;
}

std::vector<AssetNode> AssetPlacer::nodes(const AssetPlacement& placement)
{
    return cache_->nodes(placement);
}

bool AssetPlacer::place(const AssetPlacement& placement)
{
    if (!cache_->get(placement).scene) return false;
    const std::string variantName = libraryVariantName(variantOf(placement));
    const std::vector<Cache::Shared>& nodes = cache_->shared(placement);
    NativeScene& scene = cache_->context().scene;
    for (const Cache::Shared& node : nodes) {
        NativeInstance instance;
        instance.mesh = node.mesh;
        instance.transform = multiply(placement.matrix, node.transform);
        instance.object = nodes.size() == 1 ? placement.object : placement.object + "_" + node.part;
        instance.kind = placement.kind;
        instance.id = placement.id;
        instance.floor = placement.floor;
        instance.group = placement.group;
        instance.interior = placement.interior;
        instance.materials = node.materials;
        instance.tags = {"Plynth.Library", "Library.Asset:" + placement.asset};
        if (!variantName.empty()) instance.tags.push_back("Library.Variant:" + variantName);
        instance.library = NativeLibrarySource{placement.asset, variantName, std::string()};
        scene.instances.push_back(std::move(instance));
    }
    return true;
}

}

namespace {

using namespace nativesteps;
using Placement = AssetPlacement;

class ItemsStep final : public NativeStep {
public:
    std::string_view id() const override { return "items"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return 300; }

    // Places every library asset the plan uses (items, stairs, railing posts and panels, part assets) as instances of
    // the asset's meshes.
    Status run(NativeBuildContext& context) const override
    {
        const BuildPlan& plan = *context.input->plan;
        const bool any = std::any_of(plan.floors.begin(), plan.floors.end(), [](const FloorBuild& f) {
            return !f.items.empty() || std::any_of(f.stairs.begin(), f.stairs.end(), [](const StairBuild& s) { return s.asset.has_value(); });
        }) || std::any_of(plan.railingAssets.begin(), plan.railingAssets.end(), [](const auto& v) { return !v.empty(); }) ||
                         std::any_of(plan.partAssets.begin(), plan.partAssets.end(), [](const auto& v) { return !v.empty(); });
        if (!any || !context.input->library) return {};
        AssetPlacer placer(context, id());
        // Pass 0 lists the placements so their assets can be read together; pass 1 places them in plan order.
        std::vector<Placement> listed;
        for (int pass = 0; pass < 2; ++pass) {
        const auto visit = [&](const Placement& p, int counter) {
            if (pass == 0) {
                listed.push_back(p);
                return;
            }
            const bool placed = placer.place(p);
            if (placed && counter == 1) ++context.counts.items;
            if (placed && counter == 2) ++context.counts.stairs;
        };
        if (pass == 1) {
            placer.prefetch(listed);
            placer.shareAll(listed);
            if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The build was cancelled.");
        }
        for (std::size_t f = 0; f < plan.floors.size(); ++f) {
            const FloorBuild& floor = plan.floors[f];
            for (const ItemBuild& item : floor.items) {
                if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The build was cancelled.");
                Placement p;
                p.asset = item.asset;
                p.matrix = placementMatrix(item.location, item.rotationX, item.rotationY, item.rotationZ, item.scale);
                p.materials = item.materials;
                p.hiddenParts = item.hiddenParts;
                p.object = item.asset + "_" + item.id;
                p.kind = "item";
                p.id = item.id;
                p.floor = floor.id;
                visit(p, 1);
            }
            for (const StairBuild& stair : floor.stairs) {
                if (!stair.asset) continue;
                const StairAssetBuild& a = *stair.asset;
                Placement p;
                p.asset = a.id;
                p.matrix = placementMatrix(a.location, 0.0, 0.0, a.rotationZ, a.scale);
                p.materials = a.materials;
                p.hiddenParts = a.hiddenParts;
                p.object = floor.id + "_" + stair.id + "_Stair";
                p.kind = "stair";
                p.id = stair.id;
                p.floor = floor.id;
                p.interior = false;
                visit(p, 2);
            }
            if (f < plan.railingAssets.size()) {
                for (const RailingAssetPlacement& r : plan.railingAssets[f]) {
                    Placement p;
                    p.asset = r.build.asset;
                    p.matrix = placementMatrix(r.build.location, 0.0, 0.0, r.build.rotationZ, r.build.scale);
                    p.object = r.object;
                    p.kind = "railing";
                    p.id = r.railing;
                    p.floor = floor.id;
                    p.interior = false;
                    visit(p, 0);
                }
            }
            if (f < plan.partAssets.size()) {
                for (const PartAssetPlacement& a : plan.partAssets[f]) {
                    Placement p;
                    p.asset = a.build.asset;
                    p.matrix = placementMatrix(a.build.location, a.rotationX, 0.0, a.build.rotationZ, a.build.scale);
                    p.materials = a.materials;
                    p.hiddenParts = a.hiddenParts;
                    p.object = a.object;
                    p.kind = a.kind;
                    p.id = a.part;
                    p.floor = floor.id;
                    p.interior = false;
                    visit(p, 0);
                }
            }
        }
        }
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<ItemsStep>());

}

}

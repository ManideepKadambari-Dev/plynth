#include "StepSupport.h"

#include "plynth/core/native/LibraryGlb.h"

#include <map>

namespace plynth {

namespace {

using namespace nativegeo;
using namespace nativesteps;

constexpr double kDegrees = 57.295779513082320876;

// Column major product a * b.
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

// Where an asset goes: location, a turn of x then y then z (in radians) and a scale along its own axes.
NativeMatrix placementMatrix(Vec3 location, double rx, double ry, double rz, Vec3 scale)
{
    AssemblyTransform t;
    t.location = location;
    t.rotation = Vec3{rx * kDegrees, ry * kDegrees, rz * kDegrees};
    t.scale = scale;
    return nativeMatrix(t);
}

// What one asset placement needs besides its matrix.
struct Placement {
    std::string asset;
    NativeMatrix matrix = kNativeIdentity;
    std::vector<ItemMaterialBuild> materials;
    std::vector<std::string> hiddenParts;
    std::string object;   // the object name for a single node asset
    std::string kind;
    Id id;
    Id floor;
    std::string group = "props";
    bool interior = true;
};

LibraryAssetVariant variantOf(const Placement& placement)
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

// Adds a material of an asset to the scene under a key that names the asset, and gives the key.
std::string mergeMaterial(NativeScene& scene, const NativeMaterial& material, const std::string& asset)
{
    std::string key = "asset:" + asset + ":" + (material.key.empty() ? material.slot : material.key);
    for (int attempt = 0; attempt < 2; ++attempt) {
        const auto found = std::find_if(scene.materials.begin(), scene.materials.end(), [&](const NativeMaterial& m) { return m.key == key; });
        if (found == scene.materials.end()) break;
        if (found->hash == material.hash) return key;
        key += "_" + material.hash.substr(0, 6);
    }
    NativeMaterial copy = material;
    copy.key = key;
    scene.materials.push_back(std::move(copy));
    return key;
}

// Reads an asset (and converts it first when it has no asset.glb) once per variant.
class AssetCache {
public:
    explicit AssetCache(NativeBuildContext& context) : context_(context) {}

    // The scene of the asset with the variant, or null with a problem reported.
    const NativeScene* get(const Placement& placement, const LibraryAssetVariant& variant, const std::string& variantName)
    {
        const std::string key = placement.asset + "|" + variantName;
        if (const auto it = cache_.find(key); it != cache_.end()) return it->second ? &*it->second : nullptr;
        const LibraryPaths& library = *context_.input->library;
        GlbRead read = readLibraryAsset(library, placement.asset, variant);
        if (read.status.code == ErrorCode::NotFound) {
            const AssetConvertOutcome converted = convertAssetToGlb(library, placement.asset, context_.input->blender, context_.stop);
            if (converted.status.ok()) {
                read = readLibraryAsset(library, placement.asset, variant);
            } else {
                addProblem(context_, "asset_not_converted", BuildSeverity::Error,
                           "The asset " + placement.asset + " has no asset.glb yet and could not be converted: " + converted.status.message,
                           placement.floor, placement.id, "items");
                cache_[key] = std::nullopt;
                return nullptr;
            }
        }
        if (!read.status.ok()) {
            addProblem(context_, "asset_load_failed", BuildSeverity::Error,
                       "The asset " + placement.asset + " could not be read: " + read.status.message, placement.floor, placement.id, "items");
            cache_[key] = std::nullopt;
            return nullptr;
        }
        cache_[key] = std::move(read.scene);
        return &*cache_[key];
    }

private:
    NativeBuildContext& context_;
    std::map<std::string, std::optional<NativeScene>> cache_;
};

// Places every node of an asset as an instance of its mesh. False when the asset could not be read.
bool place(NativeBuildContext& context, AssetCache& cache, const Placement& placement)
{
    const LibraryAssetVariant variant = variantOf(placement);
    const std::string variantName = libraryVariantName(variant);
    const NativeScene* asset = cache.get(placement, variant, variantName);
    if (!asset) return false;
    for (std::size_t n = 0; n < asset->instances.size(); ++n) {
        const NativeInstance& node = asset->instances[n];
        if (node.mesh >= asset->meshes.size()) continue;
        const NativeMesh& source = asset->meshes[node.mesh];
        NativeMesh mesh = source;
        if (mesh.hash.empty()) setMeshHash(mesh);
        NativeInstance instance;
        instance.mesh = addSceneMesh(context.scene, std::move(mesh));
        instance.transform = multiply(placement.matrix, node.transform);
        instance.object = asset->instances.size() == 1 ? placement.object : placement.object + "_" + (node.object.empty() ? std::to_string(n + 1) : node.object);
        instance.kind = placement.kind;
        instance.id = placement.id;
        instance.floor = placement.floor;
        instance.group = placement.group;
        instance.interior = placement.interior;
        for (const NativeSubmesh& submesh : source.submeshes) {
            std::string key;
            for (const NativeMaterial& m : asset->materials) {
                if (m.slot == submesh.slot) {
                    key = mergeMaterial(context.scene, m, placement.asset);
                    break;
                }
            }
            instance.materials.push_back(key);
        }
        instance.tags = {"Plynth.Library", "Library.Asset:" + placement.asset};
        if (!variantName.empty()) instance.tags.push_back("Library.Variant:" + variantName);
        instance.library = NativeLibrarySource{placement.asset, variantName, std::string()};
        context.scene.instances.push_back(std::move(instance));
    }
    return true;
}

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
        AssetCache cache(context);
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
                if (place(context, cache, p)) ++context.counts.items;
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
                p.group = "shell";
                p.interior = false;
                if (place(context, cache, p)) ++context.counts.stairs;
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
                    p.group = "shell";
                    p.interior = false;
                    place(context, cache, p);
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
                    p.group = "shell";
                    p.interior = false;
                    place(context, cache, p);
                }
            }
        }
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<ItemsStep>());

}

}

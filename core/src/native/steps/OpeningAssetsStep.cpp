#include "AssetPlacement.h"
#include "FillKit.h"

#include "plynth/core/Exporter.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>

namespace plynth {

namespace {

using nativesteps::AssetNode;
using nativesteps::AssetPlacement;
using nativesteps::AssetPlacer;

constexpr int kOpeningAssetsOrder = 155; // before the fills, which stand in for an asset that cannot be read

// The placement of one copy of an opening's asset. Copy 1 is the opening's asset, the later ones its repeats.
AssetPlacement placementOf(const FloorBuild& floor, const OpeningBuild& opening, const OpeningAssetBuild& build, std::size_t copy)
{
    AssetPlacement p;
    p.asset = build.asset;
    p.matrix = nativesteps::placementMatrix(build.location, 0.0, 0.0, build.rotationZ, build.scale);
    p.object = build.asset + "_" + opening.id + (copy > 1 ? "_" + std::to_string(copy) : std::string());
    p.kind = opening.type == OpeningType::Window ? "window" : "door";
    p.id = opening.id;
    p.floor = floor.id;
    p.group = "openings";
    p.interior = false;
    p.walkThrough = true;
    return p;
}

// True for an asset that is the moving part alone: it fills the inside of Plynth's frame, so all of it swings.
bool isLeaf(const OpeningBuild& opening, const OpeningAssetPlacement& placed)
{
    return opening.fit == OpeningFit::LeafOnly && opening.type != OpeningType::Plain && placed.repeats.empty() && !opening.innerOutline.empty();
}

// The bottom of the hinge side of the inner outline, where the leaf turns.
Vec3 hingeOf(const FloorBuild& floor, const OpeningBuild& opening)
{
    double u = opening.innerOutline.front().x;
    double v = opening.innerOutline.front().y;
    for (const Vec2& p : opening.innerOutline) {
        u = opening.hinge == HingeEnd::Start ? std::min(u, p.x) : std::max(u, p.x);
        v = std::min(v, p.y);
    }
    nativefill::Place place;
    place.cx = opening.centre.x + opening.right.x * opening.depth;
    place.cy = opening.centre.y + opening.right.y * opening.depth;
    place.tx = opening.tangent.x;
    place.ty = opening.tangent.y;
    place.rx = opening.right.x;
    place.ry = opening.right.y;
    place.z0 = floor.elevation + opening.sill;
    place.sill = opening.sill;
    place.shear = opening.shear;
    return place(u, v, 0.0);
}

double determinantOf(const NativeMatrix& m)
{
    return m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]);
}

// The three by three part of a matrix times a vector.
Vec3 turned(const NativeMatrix& m, Vec3 v)
{
    return {m[0] * v.x + m[4] * v.y + m[8] * v.z, m[1] * v.x + m[5] * v.y + m[9] * v.z, m[2] * v.x + m[6] * v.y + m[10] * v.z};
}

// A normal moved by a matrix that may stretch or mirror: the cofactors times the normal, turned back out for a mirror.
Vec3 turnedNormal(const NativeMatrix& m, Vec3 n, double side)
{
    const Vec3 x{m[0], m[1], m[2]};
    const Vec3 y{m[4], m[5], m[6]};
    const Vec3 z{m[8], m[9], m[10]};
    const Vec3 sum = nativekit::cross(y, z) * n.x + nativekit::cross(z, x) * n.y + nativekit::cross(x, y) * n.z;
    return nativekit::normalized(sum * side);
}

// Every part of a leaf as one mesh with its hinge as the origin, since the whole leaf turns as one piece. A mirrored door gets
// its triangles turned round, so they still look outward. materials takes the material key of each slot.
NativeMesh leafMesh(const std::vector<AssetNode>& nodes, const NativeMatrix& placement, Vec3 hinge, std::vector<std::string>& materials)
{
    NativeMesh out;
    std::vector<std::string> order;
    std::map<std::string, std::vector<std::uint32_t>> indices;
    std::map<std::string, std::string> keyOfSlot;
    std::size_t sets = 0;
    bool tangents = !nodes.empty();
    for (const AssetNode& node : nodes) {
        sets = std::max(sets, node.mesh.uvs.size());
        tangents = tangents && node.mesh.tangents.size() == node.mesh.positions.size();
    }
    out.uvs.resize(sets);
    for (const AssetNode& node : nodes) {
        const NativeMesh& mesh = node.mesh;
        const NativeMatrix m = nativesteps::multiply(placement, node.transform);
        const double side = determinantOf(m) < 0.0 ? -1.0 : 1.0;
        const std::uint32_t base = static_cast<std::uint32_t>(out.positions.size());
        for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
            const Vec3 p = turned(m, nativekit::toVec(mesh.positions[i])) + Vec3{m[12], m[13], m[14]} - hinge;
            out.positions.push_back(nativekit::toFloat(p));
            const Vec3 n = i < mesh.normals.size() ? nativekit::toVec(mesh.normals[i]) : Vec3{0.0, 0.0, 1.0};
            out.normals.push_back(nativekit::toFloat(turnedNormal(m, n, side)));
            if (tangents) {
                const Float4& t = mesh.tangents[i];
                const Float3 along = nativekit::toFloat(nativekit::normalized(turned(m, {t.x, t.y, t.z})));
                out.tangents.push_back({along.x, along.y, along.z, static_cast<float>(t.w * side)});
            }
            for (std::size_t set = 0; set < sets; ++set) {
                const bool has = set < mesh.uvs.size() && i < mesh.uvs[set].size();
                out.uvs[set].push_back(has ? mesh.uvs[set][i] : Float2{});
            }
        }
        for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
            const NativeSubmesh& sub = mesh.submeshes[s];
            if (indices.count(sub.slot) == 0) order.push_back(sub.slot);
            std::vector<std::uint32_t>& run = indices[sub.slot];
            if (s < node.materials.size()) keyOfSlot[sub.slot] = node.materials[s];
            for (std::uint32_t i = sub.firstIndex; i + 2 < sub.firstIndex + sub.indexCount; i += 3) {
                run.push_back(base + mesh.indices[i]);
                run.push_back(base + mesh.indices[i + (side < 0.0 ? 2 : 1)]);
                run.push_back(base + mesh.indices[i + (side < 0.0 ? 1 : 2)]);
            }
        }
        out.translucent = out.translucent || mesh.translucent;
    }
    materials.clear();
    for (const std::string& slot : order) {
        const std::vector<std::uint32_t>& run = indices[slot];
        out.submeshes.push_back({static_cast<std::uint32_t>(out.indices.size()), static_cast<std::uint32_t>(run.size()), slot});
        out.indices.insert(out.indices.end(), run.begin(), run.end());
        materials.push_back(keyOfSlot[slot]);
    }
    return out;
}

// Places a catalog leaf or sash as a piece that swings on its hinge, as Plynth's own leaf does. The mesh is the building's
// own, since it is stretched to its frame and turns about its hinge.
void placeLeaf(NativeBuildContext& context, AssetPlacer& placer, const FloorBuild& floor, const OpeningBuild& opening, const AssetPlacement& p)
{
    const Vec3 hinge = hingeOf(floor, opening);
    NativeInstance instance;
    NativeMesh mesh = leafMesh(placer.nodes(p), p.matrix, hinge, instance.materials);
    if (mesh.indices.empty()) return;
    const bool door = p.kind == "door";
    instance.object = floor.id + "_" + opening.id + "_" + (door ? "Leaf" : "Sash");
    mesh.name = "SM_" + exportFileStem(context.input->project ? context.input->project->settings.name : std::string()) + "_" + instance.object;
    setMeshHash(mesh);
    instance.mesh = addSceneMesh(context.scene, std::move(mesh));
    instance.transform[12] = hinge.x;
    instance.transform[13] = hinge.y;
    instance.transform[14] = hinge.z;
    instance.kind = p.kind;
    instance.id = opening.id;
    instance.floor = floor.id;
    instance.group = p.group;
    instance.interior = false;
    instance.tags = {"Plynth.Part", "Part.Kind:" + p.kind};
    instance.opening = NativeOpening{opening.id, hinge, nativefill::openingAngle(opening, nativefill::openAngleOf(opening.type)), door};
    context.scene.instances.push_back(std::move(instance));
}

// Fits the catalog door or window of every opening that names one, at the places core worked out for its fit: one copy, or
// the copies of a repeat from left to right. An asset that cannot be read is a warning, and the fills step then builds
// Plynth's own door or window in the opening.
class OpeningAssetsStep final : public NativeStep {
public:
    std::string_view id() const override { return "opening_assets"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return kOpeningAssetsOrder; }

    Status run(NativeBuildContext& context) const override
    {
        const BuildPlan& plan = *context.input->plan;
        struct Fitted {
            const FloorBuild* floor;
            const OpeningBuild* opening;
            const OpeningAssetPlacement* asset;
        };
        std::vector<Fitted> fitted;
        std::vector<AssetPlacement> listed;
        for (std::size_t f = 0; f < plan.floors.size() && f < plan.finish.size(); ++f) {
            const FloorBuild& floor = plan.floors[f];
            for (const OpeningAssetPlacement& asset : plan.finish[f].openingAssets) {
                const auto opening = std::find_if(floor.openings.begin(), floor.openings.end(), [&](const OpeningBuild& o) { return o.id == asset.opening; });
                if (opening == floor.openings.end() || opening->ruined) continue;
                fitted.push_back({&floor, &*opening, &asset});
                listed.push_back(placementOf(floor, *opening, asset.build, 1));
            }
        }
        if (fitted.empty()) return {};
        AssetPlacer placer(context, id(), true);
        placer.prefetch(listed);
        for (std::size_t i = 0; i < fitted.size(); ++i) {
            if (nativekit::stopped(context)) return fail(ErrorCode::Cancelled, "The build was cancelled.");
            const FloorBuild& floor = *fitted[i].floor;
            const OpeningBuild& opening = *fitted[i].opening;
            const OpeningAssetPlacement& asset = *fitted[i].asset;
            if (const std::string why = placer.problemOf(listed[i]); !why.empty()) {
                context.failedOpeningAssets.insert(opening.id);
                nativekit::report(context, id(), "fill_asset_failed", BuildSeverity::Warning,
                                  "Opening " + opening.id + " gets the " + listed[i].kind + " Plynth builds, because its asset could not be used. " + why,
                                  floor.id, opening.id);
                continue;
            }
            if (isLeaf(opening, asset)) {
                placeLeaf(context, placer, floor, opening, listed[i]);
                continue;
            }
            placer.place(listed[i]);
            for (std::size_t k = 0; k < asset.repeats.size(); ++k) placer.place(placementOf(floor, opening, asset.repeats[k], k + 2));
        }
        return {};
    }
};

const NativeStepRegistrar kOpeningAssetsRegistrar(std::make_unique<OpeningAssetsStep>());

}

}

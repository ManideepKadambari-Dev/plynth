#include "ExportState.h"

#include "plynth/core/native/NativeBuild.h"

#include <algorithm>
#include <map>
#include <set>

namespace plynth {

namespace {

// True when the material a slot shows is see-through.
bool seesThrough(const NativeScene& scene, const std::string& slot)
{
    for (const NativeMaterial& m : scene.materials) {
        if (m.slot == slot) return m.alpha == NativeAlpha::Blend;
    }
    return false;
}

// The part of a mesh made of the chosen submeshes, with only the vertices they use.
NativeMesh partOf(const NativeMesh& mesh, const std::vector<std::size_t>& chosen)
{
    NativeMesh out;
    out.collision = AssemblyCollision::None;
    std::map<std::uint32_t, std::uint32_t> remap;
    std::vector<std::uint32_t> order;
    for (const std::size_t s : chosen) {
        const NativeSubmesh& sub = mesh.submeshes[s];
        NativeSubmesh next;
        next.slot = sub.slot;
        next.firstIndex = static_cast<std::uint32_t>(out.indices.size());
        for (std::uint32_t i = sub.firstIndex; i < sub.firstIndex + sub.indexCount; ++i) {
            const std::uint32_t old = mesh.indices[i];
            const auto found = remap.find(old);
            if (found == remap.end()) {
                remap[old] = static_cast<std::uint32_t>(order.size());
                out.indices.push_back(static_cast<std::uint32_t>(order.size()));
                order.push_back(old);
            } else {
                out.indices.push_back(found->second);
            }
        }
        next.indexCount = static_cast<std::uint32_t>(out.indices.size()) - next.firstIndex;
        out.submeshes.push_back(std::move(next));
    }
    for (const std::uint32_t old : order) {
        out.positions.push_back(mesh.positions[old]);
        if (!mesh.normals.empty()) out.normals.push_back(mesh.normals[old]);
        if (!mesh.tangents.empty()) out.tangents.push_back(mesh.tangents[old]);
        if (!mesh.colours.empty()) out.colours.push_back(mesh.colours[old]);
        if (!mesh.weathering.empty()) out.weathering.push_back(mesh.weathering[old]);
    }
    for (const std::vector<Float2>& set : mesh.uvs) {
        std::vector<Float2> uv;
        for (const std::uint32_t old : order) uv.push_back(old < set.size() ? set[old] : Float2{});
        out.uvs.push_back(std::move(uv));
    }
    return out;
}

// Cuts the see-through faces of each building mesh into a mesh of their own, so the opaque part draws with Nanite and the
// glass alone does not. A mesh that swings (an opening) or comes from the library is left whole: it is not Nanite anyway
// or has its own handling. Only for an engine link.
class GlassApartStep : public NativeStep {
public:
    std::string_view id() const override { return "glass_apart"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 50; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || !state->link) return {};
        NativeScene& scene = context.scene;
        // A mesh a leaf swings with keeps its glass for that leaf; the copies that never move (a door's still copy, a fixed
        // pane) are cut into an opaque part and a glass part of their own.
        std::set<std::size_t> moving;
        for (const NativeInstance& inst : scene.instances) {
            if (inst.opening || inst.library) moving.insert(inst.mesh);
        }
        const std::size_t count = scene.meshes.size();
        for (std::size_t m = 0; m < count; ++m) {
            std::vector<std::size_t> fixed;
            for (std::size_t i = 0; i < scene.instances.size(); ++i) {
                const NativeInstance& inst = scene.instances[i];
                if (inst.mesh == m && !inst.opening && !inst.library && inst.group != "far") fixed.push_back(i);
            }
            if (fixed.empty()) continue;
            const NativeMesh& mesh = scene.meshes[m];
            if (mesh.submeshes.size() < 2) continue;
            std::vector<std::size_t> clear;
            std::vector<std::size_t> solid;
            for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
                (seesThrough(scene, mesh.submeshes[s].slot) ? clear : solid).push_back(s);
            }
            if (clear.empty() || solid.empty()) continue;

            NativeMesh opaque = partOf(mesh, solid);
            opaque.name = mesh.name;
            opaque.collision = mesh.collision;
            opaque.hulls = mesh.hulls;
            opaque.translucent = false;
            NativeMesh glass = partOf(mesh, clear);
            glass.name = mesh.name + "_Glass";
            glass.translucent = true;
            setMeshHash(opaque);
            setMeshHash(glass);
            std::size_t opaqueIndex = m;
            if (moving.count(m) != 0) {
                opaque.name = mesh.name + "_Still";
                opaqueIndex = addSceneMesh(scene, std::move(opaque));
            } else {
                scene.meshes[m] = std::move(opaque);
            }
            const std::size_t glassIndex = addSceneMesh(scene, std::move(glass));

            for (const std::size_t i : fixed) {
                NativeInstance twin = scene.instances[i];
                std::vector<std::string> solidMaterials;
                std::vector<std::string> clearMaterials;
                const std::vector<std::string> materials = scene.instances[i].materials;
                for (const std::size_t s : solid) solidMaterials.push_back(s < materials.size() ? materials[s] : std::string());
                for (const std::size_t s : clear) clearMaterials.push_back(s < materials.size() ? materials[s] : std::string());
                scene.instances[i].mesh = opaqueIndex;
                if (!materials.empty()) scene.instances[i].materials = std::move(solidMaterials);
                twin.mesh = glassIndex;
                twin.object += "_Glass";
                twin.kind = "glass";
                twin.materials = materials.empty() ? std::vector<std::string>{} : std::move(clearMaterials);
                scene.instances.push_back(std::move(twin));
            }
        }
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<GlassApartStep>());

}

}

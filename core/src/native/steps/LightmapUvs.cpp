#include "LightmapUvs.h"

#include "StepKit.h"

#include <xatlas.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <set>
#include <thread>

namespace plynth {

namespace nativekit {

namespace {

constexpr int kTexelsPerMetre = 16;
constexpr int kPaddingTexels = 2;

}

bool addLightmapUvs(NativeMesh& mesh) {
    if (mesh.indices.size() < 3 || mesh.positions.empty()) {
        return false;
    }
    xatlas::Atlas* atlas = xatlas::Create();
    xatlas::MeshDecl decl;
    decl.vertexCount = static_cast<std::uint32_t>(mesh.positions.size());
    decl.vertexPositionData = mesh.positions.data();
    decl.vertexPositionStride = sizeof(Float3);
    decl.indexCount = static_cast<std::uint32_t>(mesh.indices.size());
    decl.indexData = mesh.indices.data();
    decl.indexFormat = xatlas::IndexFormat::UInt32;
    if (xatlas::AddMesh(atlas, decl) != xatlas::AddMeshError::Success) {
        xatlas::Destroy(atlas);
        return false;
    }
    xatlas::ChartOptions chart;
    xatlas::PackOptions pack;
    pack.padding = kPaddingTexels;
    pack.texelsPerUnit = static_cast<float>(kTexelsPerMetre);
    pack.resolution = 0;
    xatlas::Generate(atlas, chart, pack);
    const bool usable = atlas->meshCount == 1 && atlas->width > 0 && atlas->height > 0 && atlas->atlasCount == 1;
    if (!usable) {
        xatlas::Destroy(atlas);
        return false;
    }
    const xatlas::Mesh& out = atlas->meshes[0];
    if (out.indexCount != mesh.indices.size()) {
        xatlas::Destroy(atlas);
        return false;
    }
    NativeMesh next;
    next.name = mesh.name;
    next.submeshes = mesh.submeshes;
    next.collision = mesh.collision;
    next.hulls = mesh.hulls;
    next.translucent = mesh.translucent;
    next.lods.clear();
    next.uvs.resize(2);
    const float width = static_cast<float>(atlas->width);
    const float height = static_cast<float>(atlas->height);
    for (std::uint32_t i = 0; i < out.vertexCount; ++i) {
        const xatlas::Vertex& v = out.vertexArray[i];
        const std::uint32_t source = v.xref;
        next.positions.push_back(mesh.positions[source]);
        if (!mesh.normals.empty()) {
            next.normals.push_back(mesh.normals[source]);
        }
        if (!mesh.tangents.empty()) {
            next.tangents.push_back(mesh.tangents[source]);
        }
        if (!mesh.uvs.empty() && mesh.uvs[0].size() == mesh.positions.size()) {
            next.uvs[0].push_back(mesh.uvs[0][source]);
        }
        next.uvs[1].push_back({v.uv[0] / width, v.uv[1] / height});
    }
    next.indices.assign(out.indexArray, out.indexArray + out.indexCount);
    xatlas::Destroy(atlas);
    // The triangles must still be the same ones in the same order, or the slot runs would be wrong.
    for (std::size_t i = 0; i < next.indices.size(); ++i) {
        const Float3& a = next.positions[next.indices[i]];
        const Float3& b = mesh.positions[mesh.indices[i]];
        if (a.x != b.x || a.y != b.y || a.z != b.z) {
            return false;
        }
    }
    computeBounds(next);
    next.boundsMin = mesh.boundsMin;
    next.boundsMax = mesh.boundsMax;
    mesh = std::move(next);
    return true;
}

}

namespace {

constexpr int kLightmapOrder = 600;

class LightmapUvsStep final : public NativeStep {
public:
    std::string_view id() const override { return "lightmap_uvs"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return kLightmapOrder; }

    Status run(NativeBuildContext& context) const override {
        if (!context.input->lightmapUvs) {
            return {};
        }
        std::vector<NativeMesh*> todo;
        for (NativeWorkObject& o : context.objects) {
            if (o.mesh.uvs.size() < 2 && !o.mesh.indices.empty()) {
                todo.push_back(&o.mesh);
            }
        }
        for (NativeMesh& m : context.scene.meshes) {
            if (m.uvs.size() < 2 && !m.indices.empty()) {
                todo.push_back(&m);
            }
        }
        std::vector<char> failed(todo.size(), 0);
        unsigned threads = context.input->threads != 0 ? context.input->threads : std::max(1u, std::thread::hardware_concurrency());
        threads = std::max(1u, std::min<unsigned>(threads, static_cast<unsigned>(std::max<std::size_t>(1, todo.size()))));
        std::atomic<std::size_t> next{0};
        auto work = [&]() {
            while (true) {
                const std::size_t k = next.fetch_add(1);
                if (k >= todo.size() || nativekit::stopped(context)) {
                    return;
                }
                if (!nativekit::addLightmapUvs(*todo[k])) {
                    failed[k] = 1;
                }
            }
        };
        std::vector<std::thread> pool;
        for (unsigned t = 1; t < threads; ++t) {
            pool.emplace_back(work);
        }
        work();
        for (std::thread& t : pool) {
            t.join();
        }
        for (NativeMesh& m : context.scene.meshes) {
            if (m.uvs.size() >= 2) {
                setMeshHash(m);
            }
        }
        for (std::size_t k = 0; k < todo.size(); ++k) {
            if (failed[k]) {
                nativekit::report(context, "lightmap_uvs", "lightmap_uvs_failed", BuildSeverity::Warning,
                                  "The lightmap UVs of " + todo[k]->name + " could not be made.", {}, {});
            }
        }
        if (nativekit::stopped(context)) {
            return fail(ErrorCode::Cancelled, "The build was cancelled.");
        }
        return {};
    }
};

const NativeStepRegistrar kLightmapRegistrar(std::make_unique<LightmapUvsStep>());

}

}

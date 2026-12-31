#include "DisplayScene.h"

#include <plynth/core/native/GlbReader.h>
#include <plynth/core/native/MixedGlow.h>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace plynth::app {

namespace {

constexpr int kPasses = 4;
constexpr int kTextureSize = 2048;

// The level of a mesh to use when this level is asked for: its last one when it has fewer. 0 is the mesh itself.
std::size_t levelOf(const plynth::ViewMesh& mesh, std::size_t wanted)
{
    const std::size_t level = mesh.lods.empty() ? 0 : std::min(wanted, mesh.lods.size() - 1);
    return level > 0 && mesh.lods[level].indices.empty() ? 0 : level;
}

// Keeps the values of the points still in use, in their new order.
template <class T>
std::vector<T> keepUsed(const std::vector<T>& values, const std::vector<std::uint32_t>& used)
{
    std::vector<T> out;
    if (values.empty())
        return out;
    out.reserve(used.size());
    for (const std::uint32_t index : used)
        out.push_back(index < values.size() ? values[index] : T{});
    return out;
}

// A mesh with the triangles of one of its simpler levels and only the points they use.
plynth::NativeMesh simplerMesh(const plynth::NativeMesh& mesh, const plynth::ViewLod& level)
{
    constexpr std::uint32_t kUnused = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> place(mesh.positions.size(), kUnused);
    std::vector<std::uint32_t> used;
    plynth::NativeMesh out;
    out.name = mesh.name;
    out.translucent = mesh.translucent;
    out.boundsMin = mesh.boundsMin;
    out.boundsMax = mesh.boundsMax;
    out.submeshes = level.submeshes;
    out.indices.reserve(level.indices.size());
    for (const std::uint32_t index : level.indices) {
        if (place[index] == kUnused) {
            place[index] = static_cast<std::uint32_t>(used.size());
            used.push_back(index);
        }
        out.indices.push_back(place[index]);
    }
    out.positions = keepUsed(mesh.positions, used);
    out.normals = keepUsed(mesh.normals, used);
    out.tangents = keepUsed(mesh.tangents, used);
    for (const auto& uvs : mesh.uvs)
        out.uvs.push_back(keepUsed(uvs, used));
    return out;
}

// Works out the box every placement of the scene fills.
void measure(const plynth::NativeScene& scene, plynth::Float3& low, plynth::Float3& high)
{
    bool any = false;
    for (const plynth::NativeInstance& instance : scene.instances) {
        if (instance.mesh >= scene.meshes.size())
            continue;
        const plynth::NativeMesh& mesh = scene.meshes[instance.mesh];
        const plynth::NativeMatrix& m = instance.transform;
        for (int corner = 0; corner < 8; ++corner) {
            const double x = (corner & 1) ? mesh.boundsMax.x : mesh.boundsMin.x;
            const double y = (corner & 2) ? mesh.boundsMax.y : mesh.boundsMin.y;
            const double z = (corner & 4) ? mesh.boundsMax.z : mesh.boundsMin.z;
            const plynth::Float3 p{static_cast<float>(m[0] * x + m[4] * y + m[8] * z + m[12]),
                                   static_cast<float>(m[1] * x + m[5] * y + m[9] * z + m[13]),
                                   static_cast<float>(m[2] * x + m[6] * y + m[10] * z + m[14])};
            if (!any) {
                low = p;
                high = p;
                any = true;
                continue;
            }
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
    }
}

}

// One pass can take a mesh to a tenth, so a very heavy one goes through several.
void reduceForDisplay(plynth::NativeScene& scene, long long mostTriangles, std::stop_token stop)
{
    for (int pass = 0; pass < kPasses; ++pass) {
        const long long before = plynth::sceneTriangles(scene);
        if (before <= mostTriangles || stop.stop_requested())
            return;
        // Only the meshes go in, so no picture is scaled here.
        auto source = std::make_shared<plynth::NativeScene>();
        source->meshes = std::move(scene.meshes);
        const plynth::ViewScene levels = plynth::makeViewScene(source, {}, stop);
        if (stop.stop_requested()) {
            scene.meshes = std::move(source->meshes);
            return;
        }
        std::vector<long long> uses(source->meshes.size(), 0);
        for (const plynth::NativeInstance& instance : scene.instances)
            if (instance.mesh < uses.size())
                ++uses[instance.mesh];
        const auto total = [&](std::size_t wanted) {
            long long triangles = 0;
            for (std::size_t i = 0; i < source->meshes.size(); ++i) {
                const std::size_t level = levelOf(levels.meshes[i], wanted);
                const std::size_t indices = level == 0 ? source->meshes[i].indices.size() : levels.meshes[i].lods[level].indices.size();
                triangles += uses[i] * static_cast<long long>(indices / 3);
            }
            return triangles;
        };
        std::size_t most = 0;
        for (const plynth::ViewMesh& mesh : levels.meshes)
            most = std::max(most, mesh.lods.empty() ? std::size_t{0} : mesh.lods.size() - 1);
        std::size_t wanted = std::min<std::size_t>(1, most);
        while (wanted < most && total(wanted) > mostTriangles)
            ++wanted;
        const long long after = total(wanted);
        scene.meshes.clear();
        for (std::size_t i = 0; i < source->meshes.size(); ++i) {
            const std::size_t level = levelOf(levels.meshes[i], wanted);
            scene.meshes.push_back(level == 0 ? std::move(source->meshes[i])
                                              : simplerMesh(source->meshes[i], levels.meshes[i].lods[level]));
        }
        if (after * 20 > before * 19)
            return;
    }
}

DisplayLoad loadDisplayScene(const std::filesystem::path& glb, const DisplayOptions& options, std::stop_token stop)
{
    DisplayLoad out;
    plynth::GlbReadOptions read;
    read.lods = false;
    read.hulls = false;
    if (!options.textureCache.empty())
        read.imageFolder = options.textureCache / "embedded";
    plynth::GlbRead loaded = plynth::readGlb(glb, read);
    if (!loaded.status.ok()) {
        out.status = loaded.status;
        return out;
    }
    plynth::dropMixedGlow(glb.parent_path(), loaded.scene);
    const auto stopped = [&]() {
        if (stop.stop_requested())
            out.status = plynth::fail(plynth::ErrorCode::Cancelled, "Loading the model was stopped.");
        return stop.stop_requested();
    };
    if (stopped())
        return out;
    out.triangles = plynth::sceneTriangles(loaded.scene);
    measure(loaded.scene, out.low, out.high);
    reduceForDisplay(loaded.scene, options.mostTriangles, stop);
    if (stopped())
        return out;
    out.shownTriangles = plynth::sceneTriangles(loaded.scene);
    if (out.shownTriangles > std::max(kMostDrawnTriangles, options.mostTriangles)) {
        out.status = plynth::fail(plynth::ErrorCode::InvalidValue,
                                  "It is too heavy to show here, even reduced. The numbers above are still right.");
        return out;
    }

    plynth::ViewSceneOptions view;
    view.viewLods = false;
    view.textureSize = kTextureSize;
    view.textureCache = options.textureCache;
    view.graphicsMemory = options.graphicsMemory;
    // Two loads of the same asset would write the same scaled pictures at once.
    static std::mutex pictures;
    const std::lock_guard<std::mutex> guard(pictures);
    out.view = plynth::makeViewScene(std::make_shared<const plynth::NativeScene>(std::move(loaded.scene)), view, stop);
    stopped();
    return out;
}

// The folder of an asset is <library>/assets/items/<id>.
std::filesystem::path assetViewCache(const std::filesystem::path& assetFolder)
{
    return assetFolder.parent_path().parent_path().parent_path() / "cache" / "view_textures";
}

}

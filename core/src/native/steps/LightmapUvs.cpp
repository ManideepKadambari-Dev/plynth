#include "LightmapUvs.h"
#include "OwnUvLayout.h"

#include "../../Sha1.h"
#include "ExportState.h"
#include "StepKit.h"

#include "plynth/core/native/SceneMaterials.h"

#include <xatlas.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

namespace plynth {

namespace fs = std::filesystem;

namespace nativekit {

namespace {

constexpr double kTexelsPerMetre = 16.0;
constexpr double kSmallestMap = 32.0;
constexpr double kLargestMap = 2048.0;
constexpr int kPaddingTexels = 2;
constexpr std::size_t kDenseTriangles = 50000;
constexpr std::string_view kCacheFolder = "cache";
constexpr std::string_view kLinkLayouts = "lightmaps-link";
constexpr std::string_view kPlainLayouts = "lightmaps-plain";
constexpr char kLayoutMark[8] = {'P', 'L', 'Y', 'L', 'M', 'A', 'P', '2'};

// Frees an atlas when it goes out of use.
struct AtlasHolder {
    xatlas::Atlas* atlas = xatlas::Create();
    AtlasHolder() = default;
    AtlasHolder(const AtlasHolder&) = delete;
    AtlasHolder& operator=(const AtlasHolder&) = delete;
    ~AtlasHolder() { xatlas::Destroy(atlas); }
};

// The surface of a mesh in square metres.
double surfaceOf(const NativeMesh& mesh) {
    double area = 0.0;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const Vec3 a = toVec(mesh.positions[mesh.indices[i]]);
        area += 0.5 * length(cross(toVec(mesh.positions[mesh.indices[i + 1]]) - a, toVec(mesh.positions[mesh.indices[i + 2]]) - a));
    }
    return area;
}

template <typename T>
void writeList(std::ofstream& out, const std::vector<T>& list) {
    out.write(reinterpret_cast<const char*>(list.data()), static_cast<std::streamsize>(list.size() * sizeof(T)));
}

template <typename T>
void readList(std::ifstream& in, std::vector<T>& list, std::uint64_t count) {
    list.resize(static_cast<std::size_t>(count));
    in.read(reinterpret_cast<char*>(list.data()), static_cast<std::streamsize>(list.size() * sizeof(T)));
}

}

std::optional<LightmapLayout> makeLightmapLayout(const NativeMesh& mesh) {
    if (mesh.indices.size() < 3 || mesh.positions.empty()) {
        return std::nullopt;
    }
    // A small part gets a map of about 32 texels a side and a building one of about 2048, with 16 texels a metre between.
    const double side = std::sqrt(surfaceOf(mesh));
    if (!(side > 1e-6)) {
        return std::nullopt;
    }
    const double texels = std::clamp(side * kTexelsPerMetre, kSmallestMap, kLargestMap) / side;
    // Cutting up a store model of millions of triangles takes minutes, and it comes with good UV pieces of its own.
    if (mesh.indices.size() / 3 >= kDenseTriangles) {
        if (std::optional<LightmapLayout> own = makeOwnUvLayout(mesh, texels, kPaddingTexels)) {
            return own;
        }
    }
    AtlasHolder holder;
    xatlas::MeshDecl decl;
    decl.vertexCount = static_cast<std::uint32_t>(mesh.positions.size());
    decl.vertexPositionData = mesh.positions.data();
    decl.vertexPositionStride = sizeof(Float3);
    decl.indexCount = static_cast<std::uint32_t>(mesh.indices.size());
    decl.indexData = mesh.indices.data();
    decl.indexFormat = xatlas::IndexFormat::UInt32;
    if (xatlas::AddMesh(holder.atlas, decl) != xatlas::AddMeshError::Success) {
        return std::nullopt;
    }
    xatlas::ChartOptions chart;
    xatlas::PackOptions pack;
    pack.padding = kPaddingTexels;
    pack.texelsPerUnit = static_cast<float>(texels);
    pack.resolution = 0;
    xatlas::Generate(holder.atlas, chart, pack);
    const xatlas::Atlas& atlas = *holder.atlas;
    if (atlas.meshCount != 1 || atlas.width == 0 || atlas.height == 0 || atlas.atlasCount != 1) {
        return std::nullopt;
    }
    const xatlas::Mesh& out = atlas.meshes[0];
    if (out.indexCount != mesh.indices.size()) {
        return std::nullopt;
    }
    const float width = static_cast<float>(atlas.width);
    const float height = static_cast<float>(atlas.height);
    constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();
    LightmapLayout layout;
    layout.uv.assign(mesh.positions.size(), Float2{});
    layout.indices.reserve(mesh.indices.size());
    std::vector<std::uint32_t> first(mesh.positions.size(), kNone);
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> copies;
    for (std::size_t i = 0; i < mesh.indices.size(); ++i) {
        const std::uint32_t source = mesh.indices[i];
        const std::uint32_t made = out.indexArray[i];
        if (made >= out.vertexCount) {
            return std::nullopt;
        }
        const xatlas::Vertex& vertex = out.vertexArray[made];
        // The triangles must still be the same ones in the same order, or the slot runs would be wrong.
        if (vertex.xref >= mesh.positions.size() || !(mesh.positions[vertex.xref] == mesh.positions[source])) {
            return std::nullopt;
        }
        const Float2 uv{std::clamp(vertex.uv[0] / width, 0.0f, 1.0f), std::clamp(vertex.uv[1] / height, 0.0f, 1.0f)};
        if (first[source] == kNone) {
            first[source] = made;
            layout.uv[source] = uv;
        }
        if (first[source] == made || layout.uv[source] == uv) {
            layout.indices.push_back(source);
            continue;
        }
        const auto [found, added] = copies.emplace(std::make_pair(source, made), static_cast<std::uint32_t>(layout.uv.size()));
        if (added) {
            layout.extra.push_back(source);
            layout.uv.push_back(uv);
        }
        layout.indices.push_back(found->second);
    }
    return layout;
}

bool applyLightmapLayout(NativeMesh& mesh, const LightmapLayout& layout) {
    const std::size_t own = mesh.positions.size();
    if (layout.uv.size() != own + layout.extra.size() || layout.indices.size() != mesh.indices.size()) {
        return false;
    }
    for (const std::vector<Float2>& set : mesh.uvs) {
        if (set.size() != own) {
            return false;
        }
    }
    for (std::size_t i = 0; i < layout.indices.size(); ++i) {
        const std::size_t index = layout.indices[i];
        if (index >= layout.uv.size() || (index < own ? index : layout.extra[index - own]) != mesh.indices[i]) {
            return false;
        }
    }
    const auto extend = [&](auto& list) {
        if (list.size() != own) {
            return;
        }
        list.reserve(own + layout.extra.size());
        for (const std::uint32_t source : layout.extra) {
            list.push_back(list[source]);
        }
    };
    extend(mesh.normals);
    extend(mesh.tangents);
    extend(mesh.colours);
    extend(mesh.weathering);
    for (std::vector<Float2>& set : mesh.uvs) {
        extend(set);
    }
    extend(mesh.positions);
    mesh.uvs.push_back(layout.uv);
    mesh.indices = layout.indices;
    return true;
}

bool addLightmapUvs(NativeMesh& mesh) {
    const std::optional<LightmapLayout> layout = makeLightmapLayout(mesh);
    return layout && applyLightmapLayout(mesh, *layout);
}

void writeLightmapLayout(const fs::path& file, const LightmapLayout& layout) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    const std::uint64_t counts[3] = {layout.extra.size(), layout.uv.size(), layout.indices.size()};
    out.write(kLayoutMark, sizeof kLayoutMark);
    out.write(reinterpret_cast<const char*>(counts), sizeof counts);
    writeList(out, layout.extra);
    writeList(out, layout.uv);
    writeList(out, layout.indices);
}

std::optional<LightmapLayout> readLightmapLayout(const fs::path& file) {
    std::error_code ec;
    const std::uint64_t size = fs::file_size(file, ec);
    std::ifstream in(file, std::ios::binary);
    char mark[8] = {};
    std::uint64_t counts[3] = {};
    if (ec || !in || size < sizeof mark + sizeof counts) {
        return std::nullopt;
    }
    in.read(mark, sizeof mark);
    in.read(reinterpret_cast<char*>(counts), sizeof counts);
    if (std::memcmp(mark, kLayoutMark, sizeof mark) != 0 || counts[0] > size || counts[1] > size || counts[2] > size ||
        size != sizeof mark + sizeof counts + counts[0] * 4 + counts[1] * sizeof(Float2) + counts[2] * 4) {
        return std::nullopt;
    }
    LightmapLayout layout;
    readList(in, layout.extra, counts[0]);
    readList(in, layout.uv, counts[1]);
    readList(in, layout.indices, counts[2]);
    if (!in) {
        return std::nullopt;
    }
    return layout;
}

fs::path sentLightmapFolder(const fs::path& build) {
    return build / kCacheFolder / kLinkLayouts;
}

}

namespace {

using nativekit::kCacheFolder;
using nativekit::kLinkLayouts;
using nativekit::kPlainLayouts;

constexpr int kLightmapOrder = 95;
constexpr int kLateLightmapOrder = 290;
constexpr std::size_t kMaxUvSets = 7;
constexpr std::size_t kKeptTriangles = 2000;
constexpr unsigned kMaxThreads = 8;

// The name a kept unwrap has: what the unwrap is made from, which is the points and the triangles.
std::string layoutFileName(const NativeMesh& mesh) {
    Sha1 sha;
    sha.add(mesh.positions.data(), mesh.positions.size() * sizeof(Float3));
    sha.add(mesh.indices.data(), mesh.indices.size() * sizeof(std::uint32_t));
    return sha.finish() + ".uv";
}

// The meshes of a scene that get a lightmap UV map: every placed one with UVs, but not the far version, which has a
// picture of its own. An engine link leaves out the library's meshes, which live in the shared library, and meshes with
// glass, whose second UV map says how the panes open. A mesh that already has distance versions keeps the points they use.
// A joined mesh can have the name of one unwrapped before, so only a mesh that still has its map counts as done.
std::vector<std::size_t> meshesToUnwrap(const NativeScene& scene, const nativeexport::State& state) {
    const SceneMaterials shown(scene);
    std::vector<char> placed(scene.meshes.size(), 0);
    std::vector<char> left(scene.meshes.size(), 0);
    for (const NativeInstance& instance : scene.instances) {
        if (instance.mesh >= scene.meshes.size()) {
            continue;
        }
        placed[instance.mesh] = 1;
        if (instance.group == "far" || instance.kind == "far" || (state.link && instance.library)) {
            left[instance.mesh] = 1;
        }
    }
    std::vector<std::size_t> out;
    for (std::size_t m = 0; m < scene.meshes.size(); ++m) {
        const NativeMesh& mesh = scene.meshes[m];
        if (!placed[m] || left[m] || mesh.indices.empty() || mesh.uvs.empty() || !mesh.lods.empty() ||
            (mesh.uvs.size() > 1 && state.facts.lightmapped.count(mesh.name) != 0)) {
            continue;
        }
        if (mesh.uvs.size() > (state.link ? std::size_t(1) : kMaxUvSets)) {
            continue;
        }
        bool glass = mesh.translucent;
        for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
            glass = glass || shown.seesThrough(shown.ofMesh(m, s));
        }
        if (state.link && glass) {
            continue;
        }
        out.push_back(m);
    }
    // The largest first, so the cores end together.
    std::stable_sort(out.begin(), out.end(), [&](std::size_t a, std::size_t b) { return scene.meshes[a].indices.size() > scene.meshes[b].indices.size(); });
    return out;
}

// The layouts of small meshes that live changes made, kept while the program runs, since the next change needs most again.
class LiveLayouts {
public:
    std::shared_ptr<const nativekit::LightmapLayout> find(const std::string& name) {
        const std::lock_guard<std::mutex> guard(lock_);
        const auto at = layouts_.find(name);
        return at == layouts_.end() ? nullptr : at->second;
    }

    void keep(const std::string& name, std::shared_ptr<const nativekit::LightmapLayout> layout) {
        const std::lock_guard<std::mutex> guard(lock_);
        if (points_ > kMostPoints) {
            layouts_.clear();
            points_ = 0;
        }
        points_ += layout->uv.size();
        layouts_.emplace(name, std::move(layout));
    }

private:
    static constexpr std::size_t kMostPoints = 2000000;
    std::mutex lock_;
    std::map<std::string, std::shared_ptr<const nativekit::LightmapLayout>> layouts_;
    std::size_t points_ = 0;
};

// The layout of a mesh of a live change. One that was sent has the layout of the send. A large mesh that differs goes without
// until the next send, since cutting it up takes longer than everything else a live change does.
std::shared_ptr<const nativekit::LightmapLayout> liveLayout(const NativeMesh& mesh, const fs::path& sent) {
    static LiveLayouts kept;
    const std::string name = layoutFileName(mesh);
    if (std::shared_ptr<const nativekit::LightmapLayout> known = kept.find(name)) {
        return known;
    }
    std::optional<nativekit::LightmapLayout> made =
        mesh.indices.size() / 3 >= kKeptTriangles ? nativekit::readLightmapLayout(sent / name) : nativekit::makeLightmapLayout(mesh);
    if (!made) {
        return nullptr;
    }
    auto layout = std::make_shared<const nativekit::LightmapLayout>(std::move(*made));
    kept.keep(name, layout);
    return layout;
}

// Gives the meshes of an export a UV map for baked light, in which no two surfaces share a spot. It runs before the
// distance versions, which share the points of the full mesh, and once more after the steps that add meshes. The unwrap of
// a large mesh is kept in the build folder, so an export after a small change works out only the meshes that changed.
class LightmapUvsStep final : public NativeStep {
public:
    LightmapUvsStep(std::string id, int order, bool last) : id_(std::move(id)), order_(order), last_(last) {}
    std::string_view id() const override { return id_; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return order_; }

    Status run(NativeBuildContext& context) const override {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || !state->facts.write) {
            return {};
        }
        NativeScene& scene = context.scene;
        const std::vector<std::size_t> todo = meshesToUnwrap(scene, *state);
        const bool live = !state->sentLightmaps.empty();
        const fs::path kept = live || state->work.empty()
                                  ? fs::path()
                                  : state->work.parent_path() / kCacheFolder / (state->link ? kLinkLayouts : kPlainLayouts);
        std::error_code ec;
        if (!kept.empty() && !todo.empty()) {
            fs::create_directories(kept, ec);
        }
        std::vector<std::string> files(todo.size());
        std::vector<char> done(todo.size(), 0);
        unsigned threads = context.input != nullptr && context.input->threads != 0 ? context.input->threads
                                                                                   : std::max(1u, std::thread::hardware_concurrency());
        threads = std::max(1u, std::min({threads, kMaxThreads, static_cast<unsigned>(std::max<std::size_t>(1, todo.size()))}));
        std::atomic<std::size_t> next{0};
        const auto work = [&]() {
            while (true) {
                const std::size_t k = next.fetch_add(1);
                if (k >= todo.size() || nativekit::stopped(context)) {
                    return;
                }
                NativeMesh& mesh = scene.meshes[todo[k]];
                if (live) {
                    const std::shared_ptr<const nativekit::LightmapLayout> layout = liveLayout(mesh, state->sentLightmaps);
                    if (layout && nativekit::applyLightmapLayout(mesh, *layout)) {
                        done[k] = 1;
                        setMeshHash(mesh);
                    }
                    continue;
                }
                if (!kept.empty() && mesh.indices.size() / 3 >= kKeptTriangles) {
                    files[k] = layoutFileName(mesh);
                    const std::optional<nativekit::LightmapLayout> before = nativekit::readLightmapLayout(kept / files[k]);
                    if (before && nativekit::applyLightmapLayout(mesh, *before)) {
                        done[k] = 1;
                    }
                }
                if (!done[k]) {
                    const std::optional<nativekit::LightmapLayout> made = nativekit::makeLightmapLayout(mesh);
                    if (made && nativekit::applyLightmapLayout(mesh, *made)) {
                        done[k] = 1;
                        if (!files[k].empty()) {
                            nativekit::writeLightmapLayout(kept / files[k], *made);
                        }
                    }
                }
                if (done[k]) {
                    setMeshHash(mesh);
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
        if (nativekit::stopped(context)) {
            return fail(ErrorCode::Cancelled, "The export was stopped.");
        }
        for (std::size_t k = 0; k < todo.size(); ++k) {
            if (done[k]) {
                state->facts.lightmapped.insert(scene.meshes[todo[k]].name);
            }
            if (!files[k].empty()) {
                state->facts.lightmapFiles.insert(files[k]);
            }
        }
        if (!last_) {
            return {};
        }
        if (state->exteriorMesh && state->exteriorMesh->uvs.size() == 1 && nativekit::addLightmapUvs(*state->exteriorMesh)) {
            setMeshHash(*state->exteriorMesh);
        }
        state->bundleSettings.lightmapUvs = state->link && !state->facts.lightmapped.empty();
        // Unwraps of meshes this kind of export no longer has go.
        for (fs::directory_iterator it(kept, ec), end; !kept.empty() && !ec && it != end; it.increment(ec)) {
            if (state->facts.lightmapFiles.count(it->path().filename().string()) == 0) {
                std::error_code removed;
                fs::remove(it->path(), removed);
            }
        }
        return {};
    }

private:
    std::string id_;
    int order_;
    bool last_;
};

const NativeStepRegistrar kLightmapRegistrar(std::make_unique<LightmapUvsStep>("lightmap_uvs", kLightmapOrder, false));
const NativeStepRegistrar kLateLightmapRegistrar(std::make_unique<LightmapUvsStep>("lightmap_uvs_late", kLateLightmapOrder, true));

}

}

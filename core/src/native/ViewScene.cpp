#include "plynth/core/native/ViewScene.h"

#include "ViewWeathering.h"

#include "plynth/core/native/GlbReader.h"
#include "plynth/core/native/SceneMaterials.h"
#include "plynth/core/ProjectFiles.h"

#include <meshoptimizer.h>

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace plynth {

namespace {

constexpr long long kInstanceBytes = 16 * 4 + 4 * 4; // a matrix and a tint in the instance table
constexpr std::size_t kMinLodTriangles = 200;
constexpr double kFarFactor = 1.5;                    // the far version shows beyond this many building sizes
constexpr long long kDefaultBudget = 2LL * 1024 * 1024 * 1024;
constexpr long long kMostGroups = 5LL * 512 * 1024 * 1024;  // 2.5 GB: groups never fill more, however large the card is
constexpr long long kMostRam = 4LL * 1024 * 1024 * 1024;
constexpr long long kLeastCard = 1024LL * 1024 * 1024;       // a chip with less memory of its own shares the PC's
constexpr int kLargestFullMap = 4096;  // a bigger map stays at the display size: decoding it holds the window too long
constexpr double kPatchRadius = 2.0;   // a mesh up to this radius in metres gets one patch for each submesh
constexpr std::size_t kPatchTriangles = 16;
constexpr double kKeepFull = 0.75;     // a map at full size already counts as this much nearer

// The PC's free memory, or 0 when it is not known.
long long freeRam() {
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status))
        return static_cast<long long>(status.ullAvailPhys);
#endif
    return 0;
}

// The graphics memory the view may use: half of what the card gives, so the renderer, the window and other programs keep
// theirs. When the card is not known it is judged by the PC's free memory.
long long graphicsBudget(long long card) {
    if (card >= kLeastCard)
        return card / 2;
    const long long ram = freeRam();
    return ram > 0 ? std::min(ram / 4, kMostGroups) : kDefaultBudget;
}

// The RAM the view may use, with what the scene holds already counted as free.
long long ramBudgetFor(long long held) {
    const long long ram = freeRam();
    return ram > 0 ? std::min((ram + held) / 4, kMostRam) : kDefaultBudget;
}

// Threads that scale display textures when no count is asked for: a third of the PC's, since each one holds a full
// size picture in memory, and never fewer than 4 or more than 8.
unsigned textureThreads() {
    return std::clamp(std::thread::hardware_concurrency() / 3, 4u, 8u);
}

// Runs fn(i) for i below count on several threads. Stops handing out work when stop is asked for.
template <class Fn>
void parallelFor(std::size_t count, unsigned threads, const std::stop_token& stop, Fn fn) {
    if (count == 0)
        return;
    unsigned wanted = threads ? threads : std::max(1u, std::thread::hardware_concurrency());
    wanted = static_cast<unsigned>(std::min<std::size_t>(wanted, count));
    std::atomic<std::size_t> next{0};
    auto worker = [&]() {
        for (;;) {
            if (stop.stop_requested())
                return;
            const std::size_t i = next.fetch_add(1);
            if (i >= count)
                return;
            try {
                fn(i);
            } catch (...) {
            }
        }
    };
    if (wanted <= 1) {
        worker();
        return;
    }
    std::vector<std::thread> pool;
    for (unsigned t = 1; t < wanted; ++t)
        pool.emplace_back(worker);
    worker();
    for (auto& t : pool)
        t.join();
}

// The buffers the view makes for a mesh: position, normal, UV and, when the mesh has them, tangent and binormal for each
// vertex, four more numbers for each vertex of a mesh with painted weathering, and the indices. A simpler level only makes the indices shorter.
long long bufferBytes(const NativeMesh& mesh) {
    const long long floats = !mesh.tangents.empty() && mesh.tangents.size() == mesh.positions.size() ? 14 : 8;
    const long long paint = mesh.weathering.empty() ? 0 : 4;
    return static_cast<long long>(mesh.positions.size()) * (floats + paint) * 4 + static_cast<long long>(mesh.indices.size()) * 4;
}

// The RAM a scene's meshes and placements hold.
long long sceneRam(const NativeScene& scene) {
    std::size_t bytes = scene.instances.size() * sizeof(NativeInstance);
    for (const NativeMesh& mesh : scene.meshes) {
        bytes += mesh.positions.size() * sizeof(Float3) + mesh.normals.size() * sizeof(Float3) +
                 mesh.tangents.size() * sizeof(Float4) + mesh.colours.size() * sizeof(Float4) +
                 mesh.weathering.size() * (sizeof(Float4) + sizeof(Float3)) +
                 mesh.indices.size() * sizeof(std::uint32_t);
        for (const auto& uv : mesh.uvs)
            bytes += uv.size() * sizeof(Float2);
        for (const auto& lod : mesh.lods)
            bytes += lod.indices.size() * sizeof(std::uint32_t);
    }
    return static_cast<long long>(bytes);
}

// Works out how the painted meshes show their weathering, from the materials the first batch of each mesh has.
void shadePaintedMeshes(ViewScene& view, const std::unordered_map<std::string, std::size_t>& materialByKey, unsigned threads,
                        const std::stop_token& stop) {
    const NativeScene& scene = *view.scene;
    std::unordered_map<std::size_t, const ViewBatch*> batchOf;
    std::vector<std::size_t> painted;
    std::unordered_map<std::string, std::size_t> meanOf;
    std::vector<const NativeMaterial*> materials;
    for (const auto& group : view.groups) {
        for (const auto& batch : group.batches) {
            const NativeMesh& mesh = scene.meshes[batch.mesh];
            if (mesh.weathering.empty() || mesh.weathering.size() != mesh.positions.size() || !batchOf.emplace(batch.mesh, &batch).second)
                continue;
            painted.push_back(batch.mesh);
            for (const std::string& key : batch.materials) {
                const auto found = materialByKey.find(key);
                if (meanOf.emplace(key, materials.size()).second)
                    materials.push_back(found != materialByKey.end() ? &scene.materials[found->second] : nullptr);
            }
        }
    }
    std::vector<std::array<float, 3>> means(materials.size(), std::array<float, 3>{0.5f, 0.5f, 0.5f});
    parallelFor(materials.size(), threads != 0 ? threads : textureThreads(), stop, [&](std::size_t i) {
        if (materials[i] == nullptr)
            return;
        std::filesystem::path picture;
        for (const LibraryTexture& texture : materials[i]->textures) {
            if (texture.role != "base_color")
                continue;
            picture = texture.file;
            for (const ViewTexture& shown : view.textures)
                if (!texture.hash.empty() && shown.hash == texture.hash && !shown.display.empty())
                    picture = shown.display;
        }
        means[i] = nativeview::meanBaseColour(*materials[i], picture);
    });
    parallelFor(painted.size(), threads, stop, [&](std::size_t i) {
        std::vector<std::array<float, 3>> bases;
        for (const std::string& key : batchOf.at(painted[i])->materials)
            bases.push_back(means[meanOf.at(key)]);
        view.meshes[painted[i]].shade = nativeview::weatheringShade(scene.meshes[painted[i]], bases);
    });
}

double meshRadius(const NativeMesh& mesh) {
    const double dx = mesh.boundsMax.x - mesh.boundsMin.x;
    const double dy = mesh.boundsMax.y - mesh.boundsMin.y;
    const double dz = mesh.boundsMax.z - mesh.boundsMin.z;
    return 0.5 * std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The view LODs of one mesh: each submesh is made simpler on its own with its border kept, so slots survive.
std::vector<ViewLod> makeLods(const NativeMesh& mesh) {
    std::vector<ViewLod> out(1);
    const std::size_t triangles = mesh.indices.size() / 3;
    if (triangles < kMinLodTriangles || mesh.positions.empty())
        return out;
    struct Level {
        double ratio;
        float error;
        double distance;
    };
    static constexpr Level levels[] = {{0.5, 0.01f, 30.0}, {0.25, 0.03f, 80.0}, {0.1, 0.08f, 200.0}};
    const double reach = std::max(1.0, meshRadius(mesh) / 5.0);

    std::vector<NativeSubmesh> subs = mesh.submeshes;
    if (subs.empty())
        subs.push_back({0, static_cast<std::uint32_t>(mesh.indices.size()), std::string()});

    std::size_t previous = triangles;
    for (const auto& level : levels) {
        ViewLod lod;
        lod.fromDistance = level.distance * reach;
        for (const auto& sub : subs) {
            NativeSubmesh made;
            made.firstIndex = static_cast<std::uint32_t>(lod.indices.size());
            made.slot = sub.slot;
            const std::size_t count = sub.indexCount - sub.indexCount % 3;
            if (count >= 3 && static_cast<std::size_t>(sub.firstIndex) + count <= mesh.indices.size()) {
                const std::size_t target = std::max<std::size_t>(3, static_cast<std::size_t>(count * level.ratio) / 3 * 3);
                std::vector<unsigned int> simpler(count);
                float error = 0.0f;
                const std::size_t got = meshopt_simplify(
                    simpler.data(), mesh.indices.data() + sub.firstIndex, count, &mesh.positions[0].x, mesh.positions.size(),
                    sizeof(Float3), target, level.error, meshopt_SimplifyLockBorder, &error);
                simpler.resize(got);
                lod.indices.insert(lod.indices.end(), simpler.begin(), simpler.end());
                made.indexCount = static_cast<std::uint32_t>(got);
            }
            lod.submeshes.push_back(std::move(made));
        }
        const std::size_t now = lod.indices.size() / 3;
        if (now * 10 > previous * 9)
            continue; // not worth a level
        previous = now;
        out.push_back(std::move(lod));
    }
    return out;
}

// The boxes of a mesh's triangles, a few neighbours in each. A small mesh gets one box for each submesh.
std::vector<ViewPatch> makePatches(const NativeMesh& mesh) {
    std::vector<NativeSubmesh> subs = mesh.submeshes;
    if (subs.empty())
        subs.push_back({0, static_cast<std::uint32_t>(mesh.indices.size()), std::string()});
    const bool compact = meshRadius(mesh) <= kPatchRadius;
    std::vector<ViewPatch> out;
    for (std::size_t s = 0; s < subs.size(); ++s) {
        const std::size_t first = subs[s].firstIndex;
        const std::size_t end = std::min(first + subs[s].indexCount, mesh.indices.size());
        const std::size_t step = compact ? std::max<std::size_t>(subs[s].indexCount, 1) : kPatchTriangles * 3;
        for (std::size_t from = first; from < end; from += step) {
            ViewPatch patch;
            patch.submesh = static_cast<std::uint32_t>(s);
            bool any = false;
            for (std::size_t i = from; i < std::min(from + step, end); ++i) {
                if (mesh.indices[i] >= mesh.positions.size())
                    continue;
                const Float3& p = mesh.positions[mesh.indices[i]];
                if (!any) {
                    patch.low = p;
                    patch.high = p;
                    any = true;
                    continue;
                }
                patch.low = {std::min(patch.low.x, p.x), std::min(patch.low.y, p.y), std::min(patch.low.z, p.z)};
                patch.high = {std::max(patch.high.x, p.x), std::max(patch.high.y, p.y), std::max(patch.high.z, p.z)};
            }
            if (any)
                out.push_back(patch);
        }
    }
    return out;
}

// The graphics memory of a picture of this size with its smaller levels, four bytes for each pixel.
long long pictureBytes(int width, int height) {
    return static_cast<long long>(width) * height * 4 * 4 / 3;
}

std::array<float, 16> toFloat(const NativeMatrix& m) {
    std::array<float, 16> out{};
    for (std::size_t i = 0; i < 16; ++i)
        out[i] = static_cast<float>(m[i]);
    return out;
}

std::string textureKey(const LibraryTexture& texture) {
    return texture.hash.empty() ? pathToUtf8(texture.file) : texture.hash;
}

std::string textureKey(const ViewTexture& texture) {
    return texture.hash.empty() ? pathToUtf8(texture.full) : texture.hash;
}

int longestSide(const LibraryTexture& texture) {
    return std::max(texture.width, texture.height);
}

// The size a texture is shown at: itself when it fits, else scaled to size on its longest side.
std::pair<int, int> displayDimensions(const LibraryTexture& texture, int size) {
    const int longest = longestSide(texture);
    if (longest <= size || longest <= 0)
        return {texture.width, texture.height};
    const double scale = static_cast<double>(size) / longest;
    return {std::max(1, static_cast<int>(std::lround(texture.width * scale))),
            std::max(1, static_cast<int>(std::lround(texture.height * scale)))};
}

bool readFileBytes(const std::filesystem::path& file, std::vector<unsigned char>& bytes) {
    std::ifstream in(file, std::ios::binary);
    if (!in)
        return false;
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !bytes.empty();
}

// Makes the scaled copy of a texture once. True when the display file now exists.
bool makeDisplayTexture(const ViewTexture& texture, int width, int height) {
    std::error_code ec;
    if (std::filesystem::exists(texture.display, ec))
        return true;
    std::vector<unsigned char> bytes;
    if (!readFileBytes(texture.full, bytes))
        return false;
    const cv::Mat source = cv::imdecode(bytes, cv::IMREAD_UNCHANGED);
    if (source.empty())
        return false;
    cv::Mat scaled;
    cv::resize(source, scaled, cv::Size(width, height), 0, 0, cv::INTER_AREA);
    std::vector<unsigned char> encoded;
    if (!cv::imencode(".png", scaled, encoded))
        return false;
    std::filesystem::create_directories(texture.display.parent_path(), ec);
    auto temp = texture.display;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::binary);
        if (!out)
            return false;
        out.write(reinterpret_cast<const char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
        if (!out)
            return false;
    }
    std::filesystem::rename(temp, texture.display, ec);
    if (ec) {
        std::filesystem::remove(temp, ec);
        return std::filesystem::exists(texture.display, ec);
    }
    return true;
}

std::string megabytes(long long bytes) {
    return std::to_string((bytes + 524288) / 1048576) + " MB";
}

struct BatchState {
    ViewBatch batch;
    bool anyTint = false;
};

struct GroupState {
    ViewGroup group;
    std::vector<BatchState> batches;
    std::unordered_map<std::string, std::size_t> byKey;
    std::unordered_set<std::size_t> meshes;
    std::unordered_set<std::string> materials;
    long long instances = 0;
    long long tints = 0;
};

}

ViewScene makeViewScene(std::shared_ptr<const NativeScene> scene, const ViewSceneOptions& options, std::stop_token stop) {
    ViewScene view;
    view.scene = scene;
    view.budget = options.memoryBudget > 0 ? options.memoryBudget : graphicsBudget(options.graphicsMemory);
    view.groupBudget = view.budget - view.budget / 3;
    if (options.memoryBudget <= 0)
        view.groupBudget = std::min(view.groupBudget, kMostGroups);
    const long long held = scene ? sceneRam(*scene) : 0;
    view.ramBudget = options.ramBudget > 0 ? options.ramBudget : ramBudgetFor(held);
    if (!scene)
        return view;
    const NativeScene& s = *scene;
    const int textureSize = std::clamp(options.textureSize, 256, 8192);

    view.meshes.resize(s.meshes.size());
    for (std::size_t i = 0; i < s.meshes.size(); ++i)
        view.meshes[i].mesh = i;
    if (options.viewLods) {
        parallelFor(s.meshes.size(), options.threads, stop, [&](std::size_t i) {
            view.meshes[i].lods = makeLods(s.meshes[i]);
        });
    } else {
        for (ViewMesh& mesh : view.meshes)
            mesh.lods.resize(1);
    }
    parallelFor(s.meshes.size(), options.threads, stop, [&](std::size_t i) {
        view.meshes[i].patches = makePatches(s.meshes[i]);
    });
    view.ramBase = held + static_cast<long long>(s.instances.size()) * (kInstanceBytes + 4);
    for (std::size_t i = 0; i < s.meshes.size(); ++i) {
        view.meshes[i].bytes = bufferBytes(s.meshes[i]);
        view.ramBase += static_cast<long long>(view.meshes[i].patches.size() * sizeof(ViewPatch));
        for (const ViewLod& lod : view.meshes[i].lods)
            view.ramBase += static_cast<long long>(lod.indices.size()) * 4;
    }

    const SceneMaterials shown(s);
    std::unordered_map<std::string, std::size_t> materialByKey;
    for (std::size_t i = 0; i < s.materials.size(); ++i)
        materialByKey.emplace(s.materials[i].key, i);

    std::unordered_map<std::string, std::size_t> floorOrder;
    for (std::size_t i = 0; i < s.floors.size(); ++i)
        floorOrder.emplace(s.floors[i].id, i);
    // 0 shell, 1 site, 2 far, then one interior per floor
    std::vector<GroupState> states(3 + s.floors.size());
    states[0].group.kind = ViewGroupKind::Shell;
    states[1].group.kind = ViewGroupKind::Site;
    states[2].group.kind = ViewGroupKind::Far;
    for (std::size_t i = 0; i < s.floors.size(); ++i) {
        states[3 + i].group.kind = ViewGroupKind::Interior;
        states[3 + i].group.floor = s.floors[i].id;
    }

    for (std::size_t number = 0; number < s.instances.size(); ++number) {
        const NativeInstance& instance = s.instances[number];
        if (stop.stop_requested())
            break;
        if (instance.mesh >= s.meshes.size())
            continue;
        const NativeMesh& mesh = s.meshes[instance.mesh];
        std::size_t target = 0;
        if (instance.group == "far" || instance.group == "exterior") {
            target = 2;
        } else if (instance.floor.empty()) {
            target = 1;
        } else if (instance.interior) {
            auto it = floorOrder.find(instance.floor);
            if (it == floorOrder.end()) {
                it = floorOrder.emplace(instance.floor, states.size() - 3).first;
                GroupState extra;
                extra.group.kind = ViewGroupKind::Interior;
                extra.group.floor = instance.floor;
                states.push_back(std::move(extra));
            }
            target = 3 + it->second;
        }
        GroupState& state = states[target];

        const std::size_t slots = std::max<std::size_t>(1, mesh.submeshes.size());
        std::vector<std::string> materials(slots);
        std::string key = std::to_string(instance.mesh) + '\1' + instance.kind + '\1' + instance.floor;
        for (std::size_t i = 0; i < slots; ++i) {
            if (i < instance.materials.size() && !instance.materials[i].empty()) {
                materials[i] = instance.materials[i];
            } else if (i < mesh.submeshes.size()) {
                const std::size_t found = shown.ofSlot(mesh.submeshes[i].slot);
                materials[i] = found != SceneMaterials::kNone ? s.materials[found].key : mesh.submeshes[i].slot;
            }
            key.push_back('\0');
            key += materials[i];
        }
        auto found = state.byKey.find(key);
        if (found == state.byKey.end()) {
            found = state.byKey.emplace(key, state.batches.size()).first;
            BatchState made;
            made.batch.mesh = instance.mesh;
            made.batch.kind = instance.kind;
            made.batch.floor = instance.floor;
            made.batch.materials = materials;
            state.batches.push_back(std::move(made));
            for (const auto& m : materials)
                state.materials.insert(m);
        }
        BatchState& batch = state.batches[found->second];
        batch.batch.transforms.push_back(toFloat(instance.transform));
        std::array<float, 4> tint{1.0f, 1.0f, 1.0f, 1.0f};
        if (instance.customData.size() >= 3) {
            tint = {static_cast<float>(instance.customData[0]), static_cast<float>(instance.customData[1]),
                    static_cast<float>(instance.customData[2]), 1.0f};
            batch.anyTint = true;
        }
        batch.batch.tints.push_back(tint);
        batch.batch.instances.push_back(static_cast<std::uint32_t>(number));
        state.meshes.insert(instance.mesh);
        ++state.instances;
        state.group.triangles += static_cast<long long>(mesh.indices.size() / 3);
    }

    // display textures: the ones the shown materials use, each once
    std::unordered_map<std::string, std::size_t> textureIndex;
    std::unordered_map<std::string, std::pair<int, int>> textureDims;
    std::unordered_map<std::string, int> textureLongest;
    {
        std::unordered_set<std::string> used;
        for (const auto& state : states)
            used.insert(state.materials.begin(), state.materials.end());
        view.materialTextures.resize(s.materials.size());
        for (std::size_t m = 0; m < s.materials.size(); ++m) {
            const NativeMaterial& material = s.materials[m];
            if (!used.count(material.key))
                continue;
            std::vector<std::size_t>& maps = view.materialTextures[m];
            for (const auto& texture : material.textures) {
                const std::string key = textureKey(texture);
                const auto known = textureIndex.find(key);
                const std::size_t index = known != textureIndex.end() ? known->second : view.textures.size();
                if (std::find(maps.begin(), maps.end(), index) == maps.end())
                    maps.push_back(index);
                if (known != textureIndex.end())
                    continue;
                textureIndex.emplace(key, index);
                const auto dims = displayDimensions(texture, textureSize);
                textureDims.emplace(key, dims);
                textureLongest.emplace(key, longestSide(texture));
                ViewTexture made;
                made.hash = texture.hash;
                made.full = texture.file;
                made.display = texture.file;
                made.displaySize = std::max(dims.first, dims.second);
                made.fullSize = longestSide(texture);
                made.displayBytes = pictureBytes(dims.first, dims.second);
                made.fullBytes = pictureBytes(texture.width, texture.height);
                if (longestSide(texture) > textureSize && !options.textureCache.empty() && !texture.hash.empty())
                    made.display = options.textureCache / (texture.hash + "_" + std::to_string(textureSize) + ".png");
                view.textures.push_back(std::move(made));
            }
        }
    }
    // A big library map takes a quarter of a gigabyte to scale, so a few at a time keeps the peak low.
    parallelFor(view.textures.size(), options.threads != 0 ? options.threads : textureThreads(), stop, [&](std::size_t i) {
        ViewTexture& texture = view.textures[i];
        if (texture.display == texture.full)
            return;
        const auto dims = textureDims.find(textureKey(texture));
        if (dims == textureDims.end() || !makeDisplayTexture(texture, dims->second.first, dims->second.second)) {
            texture.display = texture.full;
            texture.displaySize = 0;
        }
    });
    for (auto& texture : view.textures) {
        if (texture.display == texture.full && texture.displaySize == 0) {
            const auto longest = textureLongest.find(textureKey(texture));
            if (longest != textureLongest.end())
                texture.displaySize = longest->second;
        }
        if (texture.display == texture.full)
            texture.displayBytes = texture.fullBytes;
    }

    std::unordered_set<std::size_t> allMeshes;
    for (auto& state : states) {
        if (state.batches.empty())
            continue;
        long long bytes = state.instances * kInstanceBytes;
        for (std::size_t mesh : state.meshes) {
            bytes += view.meshes[mesh].bytes;
            allMeshes.insert(mesh);
        }
        state.group.ramBytes = bytes;
        std::unordered_set<std::size_t> seen;
        for (const auto& key : state.materials) {
            const auto it = materialByKey.find(key);
            if (it == materialByKey.end())
                continue;
            for (const std::size_t texture : view.materialTextures[it->second])
                if (seen.insert(texture).second)
                    bytes += view.textures[texture].displayBytes;
        }
        state.group.bytes = bytes;
        for (auto& b : state.batches) {
            if (!b.anyTint)
                b.batch.tints.clear();
            state.group.batches.push_back(std::move(b.batch));
        }
        view.groups.push_back(std::move(state.group));
    }

    shadePaintedMeshes(view, materialByKey, options.threads, stop);

    std::vector<std::size_t> everyGroup(view.groups.size());
    for (std::size_t i = 0; i < everyGroup.size(); ++i)
        everyGroup[i] = i;
    view.bytes = viewGroupBytes(view, everyGroup);
    view.ramBytes = view.ramBase;
    for (const auto& group : view.groups)
        for (const auto& batch : group.batches)
            view.ramBytes += static_cast<long long>(batch.transforms.size()) * kInstanceBytes;
    for (const std::size_t mesh : allMeshes)
        view.ramBytes += view.meshes[mesh].bytes;
    static const std::string kRooms = " Rooms load nearest first while they fit, and the rest stay unloaded until you go inside or cut to a floor.";
    if (view.bytes > view.groupBudget)
        view.warning = "This building needs about " + megabytes(view.bytes) + " of graphics memory to show in full, more than the " +
                       megabytes(view.groupBudget) + " the 3D view may fill with it." + kRooms;
    else if (view.ramBytes > view.ramBudget)
        view.warning = "This building needs about " + megabytes(view.ramBytes) + " of the PC's memory to show in full, more than the " +
                       megabytes(view.ramBudget) + " the 3D view may use." + kRooms;
    return view;
}

ViewSceneLoad loadViewScene(const std::filesystem::path& glbFile, const ViewSceneOptions& options, std::stop_token stop) {
    ViewSceneLoad out;
    GlbReadOptions read;
    if (!options.textureCache.empty())
        read.imageFolder = options.textureCache / "embedded";
    read.lods = false;
    read.hulls = false;
    GlbRead loaded = readGlb(glbFile, read);
    if (!loaded.status.ok()) {
        out.status = loaded.status;
        return out;
    }
    if (stop.stop_requested()) {
        out.status = fail(ErrorCode::Cancelled, "The 3D view was stopped before it finished loading.");
        return out;
    }
    out.view = makeViewScene(std::make_shared<const NativeScene>(std::move(loaded.scene)), options, stop);
    if (stop.stop_requested())
        out.status = fail(ErrorCode::Cancelled, "The 3D view was stopped before it finished loading.");
    return out;
}

namespace {

struct Box {
    double lo[3] = {1e300, 1e300, 1e300};
    double hi[3] = {-1e300, -1e300, -1e300};
    bool empty() const { return lo[0] > hi[0]; }
};

// The box the shell's instances fill, from their positions and the size of their meshes.
Box shellBox(const ViewScene& view) {
    Box box;
    if (!view.scene)
        return box;
    for (int pass = 0; pass < 2 && box.empty(); ++pass) {
        for (const auto& group : view.groups) {
            if (pass == 0 ? group.kind != ViewGroupKind::Shell : group.kind == ViewGroupKind::Far)
                continue;
            for (const auto& batch : group.batches) {
                if (batch.mesh >= view.scene->meshes.size())
                    continue;
                const double radius = meshRadius(view.scene->meshes[batch.mesh]);
                for (const auto& m : batch.transforms) {
                    const double scale = std::max({std::sqrt(double(m[0]) * m[0] + double(m[1]) * m[1] + double(m[2]) * m[2]),
                                                   std::sqrt(double(m[4]) * m[4] + double(m[5]) * m[5] + double(m[6]) * m[6]),
                                                   std::sqrt(double(m[8]) * m[8] + double(m[9]) * m[9] + double(m[10]) * m[10])});
                    const double reach = radius * scale;
                    for (int a = 0; a < 3; ++a) {
                        const double c = m[12 + a];
                        box.lo[a] = std::min(box.lo[a], c - reach);
                        box.hi[a] = std::max(box.hi[a], c + reach);
                    }
                }
            }
        }
    }
    return box;
}

}

std::vector<std::size_t> visibleViewGroups(const ViewScene& view, const ViewCamera& camera) {
    std::vector<std::size_t> out;
    std::vector<std::size_t> interiors;
    long long used = 0;
    long long ram = view.ramBase;
    for (std::size_t i = 0; i < view.groups.size(); ++i) {
        const auto kind = view.groups[i].kind;
        if (kind == ViewGroupKind::Shell || kind == ViewGroupKind::Site) {
            out.push_back(i);
            used += view.groups[i].bytes;
            ram += view.groups[i].ramBytes;
        } else if (kind == ViewGroupKind::Interior) {
            interiors.push_back(i);
        }
    }

    const Box box = shellBox(view);
    bool insideBuilding = false;
    double farDistance = 0.0;
    double buildingSize = 0.0;
    if (!box.empty()) {
        const double p[3] = {camera.position.x, camera.position.y, camera.position.z};
        double outside = 0.0;
        double size = 0.0;
        for (int a = 0; a < 3; ++a) {
            const double d = std::max({box.lo[a] - p[a], 0.0, p[a] - box.hi[a]});
            outside += d * d;
            size = std::max(size, box.hi[a] - box.lo[a]);
        }
        farDistance = std::sqrt(outside);
        buildingSize = size;
        insideBuilding = outside == 0.0;
        if (farDistance > kFarFactor * std::max(size, 1.0))
            for (std::size_t i = 0; i < view.groups.size(); ++i)
                if (view.groups[i].kind == ViewGroupKind::Far) {
                    out.push_back(i);
                    used += view.groups[i].bytes;
                    ram += view.groups[i].ramBytes;
                }
    }

    auto floorMiddle = [&](const Id& floor) {
        if (view.scene)
            for (const auto& f : view.scene->floors)
                if (f.id == floor)
                    return 0.5 * (f.elevation + f.top);
        return 0.0;
    };
    auto floorHolds = [&](const Id& floor, double z) {
        if (view.scene)
            for (const auto& f : view.scene->floors)
                if (f.id == floor)
                    return z >= f.elevation && z <= f.top;
        return false;
    };

    std::vector<std::size_t> optional;
    for (std::size_t i : interiors) {
        const Id& floor = view.groups[i].floor;
        const bool cut = camera.cutFloor && *camera.cutFloor == floor;
        const bool inside = insideBuilding && floorHolds(floor, camera.position.z);
        const bool needed = std::find(camera.needed.begin(), camera.needed.end(), i) != camera.needed.end();
        if (cut || inside || needed) {
            out.push_back(i);
            used += view.groups[i].bytes;
            ram += view.groups[i].ramBytes;
        } else {
            optional.push_back(i);
        }
    }
    // Each floor counts in full, even what it shares with another, which also keeps the number of draws low.
    // Close to the building the rooms behind the glass are wanted too, nearest floors first while the budget allows.
    const bool wantsInterior = insideBuilding || camera.cutFloor.has_value() || (!box.empty() && farDistance <= kFarFactor * std::max(buildingSize, 1.0));
    if (!wantsInterior)
        optional.clear();
    std::stable_sort(optional.begin(), optional.end(), [&](std::size_t a, std::size_t b) {
        return std::abs(floorMiddle(view.groups[a].floor) - camera.position.z) <
               std::abs(floorMiddle(view.groups[b].floor) - camera.position.z);
    });
    for (std::size_t i : optional) {
        if (used + view.groups[i].bytes > view.groupBudget || ram + view.groups[i].ramBytes > view.ramBudget)
            break;
        out.push_back(i);
        used += view.groups[i].bytes;
        ram += view.groups[i].ramBytes;
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::size_t viewLodFor(const ViewMesh& mesh, double distance) {
    std::size_t level = 0;
    for (std::size_t i = 1; i < mesh.lods.size(); ++i)
        if (distance >= mesh.lods[i].fromDistance)
            level = i;
    return level;
}

long long viewGroupBytes(const ViewScene& view, const std::vector<std::size_t>& groups) {
    if (!view.scene)
        return 0;
    std::unordered_map<std::string, std::size_t> materialByKey;
    for (std::size_t i = 0; i < view.scene->materials.size(); ++i)
        materialByKey.emplace(view.scene->materials[i].key, i);
    std::unordered_set<std::size_t> meshes;
    std::unordered_set<std::size_t> textures;
    long long bytes = 0;
    for (const std::size_t g : groups) {
        if (g >= view.groups.size())
            continue;
        for (const ViewBatch& batch : view.groups[g].batches) {
            bytes += static_cast<long long>(batch.transforms.size()) * kInstanceBytes;
            if (batch.mesh < view.meshes.size() && meshes.insert(batch.mesh).second)
                bytes += view.meshes[batch.mesh].bytes;
            for (const std::string& key : batch.materials) {
                const auto found = materialByKey.find(key);
                if (found == materialByKey.end() || found->second >= view.materialTextures.size())
                    continue;
                for (const std::size_t texture : view.materialTextures[found->second])
                    if (textures.insert(texture).second)
                        bytes += view.textures[texture].displayBytes;
            }
        }
    }
    return bytes;
}

ViewShowOnly viewObjectsNamed(const ViewScene& view, const std::vector<std::string>& names) {
    ViewShowOnly out;
    if (!view.scene || names.empty())
        return out;
    const std::unordered_set<std::string> wanted(names.begin(), names.end());
    const auto carries = [&](const NativeInstance& instance) {
        if (wanted.count(instance.object))
            return true;
        // A part of an item: "<asset>_<item>_<part>" belongs to "<asset>_<item>".
        if (instance.id.empty())
            return false;
        const std::string middle = "_" + instance.id + "_";
        for (std::size_t at = instance.object.find(middle); at != std::string::npos; at = instance.object.find(middle, at + 1))
            if (wanted.count(instance.object.substr(0, at + middle.size() - 1)))
                return true;
        return false;
    };
    const std::vector<NativeInstance>& instances = view.scene->instances;
    out.instances.assign(instances.size(), 0);
    for (std::size_t g = 0; g < view.groups.size(); ++g) {
        bool any = false;
        for (const ViewBatch& batch : view.groups[g].batches) {
            for (const std::uint32_t i : batch.instances) {
                if (i >= instances.size() || !carries(instances[i]))
                    continue;
                out.instances[i] = 1;
                ++out.matched;
                any = true;
            }
        }
        if (any)
            out.groups.push_back(g);
    }
    return out;
}

std::vector<double> viewBatchDistances(const ViewScene& view, const ViewBatch& batch, const Vec3& point, double reach,
                                       const std::vector<char>* only) {
    std::vector<double> out(batch.materials.size(), std::numeric_limits<double>::infinity());
    if (!view.scene || batch.mesh >= view.meshes.size())
        return out;
    const ViewMesh& shown = view.meshes[batch.mesh];
    const NativeMesh& mesh = view.scene->meshes[shown.mesh];
    const double radius = meshRadius(mesh);
    const double cx = 0.5 * (double(mesh.boundsMax.x) + mesh.boundsMin.x);
    const double cy = 0.5 * (double(mesh.boundsMax.y) + mesh.boundsMin.y);
    const double cz = 0.5 * (double(mesh.boundsMax.z) + mesh.boundsMin.z);
    for (std::size_t n = 0; n < batch.transforms.size(); ++n) {
        if (only && n < batch.instances.size() && batch.instances[n] < only->size() && !(*only)[batch.instances[n]])
            continue;
        const auto& f = batch.transforms[n];
        const double a = f[0], b = f[4], c = f[8];
        const double d = f[1], e = f[5], g = f[9];
        const double h = f[2], k = f[6], l = f[10];
        // The point seen from the placement's origin, then a sphere round the mesh that rules the far placements out.
        const double px = point.x - f[12], py = point.y - f[13], pz = point.z - f[14];
        const double scale = std::max({std::sqrt(a * a + d * d + h * h), std::sqrt(b * b + e * e + k * k), std::sqrt(c * c + g * g + l * l)});
        const double ox = a * cx + b * cy + c * cz - px;
        const double oy = d * cx + e * cy + g * cz - py;
        const double oz = h * cx + k * cy + l * cz - pz;
        const double limit = reach + radius * scale;
        if (ox * ox + oy * oy + oz * oz >= limit * limit)
            continue;
        const double det = a * (e * l - g * k) - b * (d * l - g * h) + c * (d * k - e * h);
        if (std::abs(det) < 1e-12)
            continue;
        // The point in the mesh's own frame.
        const double x = ((e * l - g * k) * px + (c * k - b * l) * py + (b * g - c * e) * pz) / det;
        const double y = ((g * h - d * l) * px + (a * l - c * h) * py + (c * d - a * g) * pz) / det;
        const double z = ((d * k - e * h) * px + (b * h - a * k) * py + (a * e - b * d) * pz) / det;
        for (const ViewPatch& patch : shown.patches) {
            if (patch.submesh >= out.size())
                continue;
            const double qx = std::clamp(x, double(patch.low.x), double(patch.high.x)) - x;
            const double qy = std::clamp(y, double(patch.low.y), double(patch.high.y)) - y;
            const double qz = std::clamp(z, double(patch.low.z), double(patch.high.z)) - z;
            const double wx = a * qx + b * qy + c * qz;
            const double wy = d * qx + e * qy + g * qz;
            const double wz = h * qx + k * qy + l * qz;
            const double distance = std::sqrt(wx * wx + wy * wy + wz * wz);
            if (distance < reach && distance < out[patch.submesh])
                out[patch.submesh] = distance;
        }
    }
    return out;
}

std::vector<std::size_t> fullViewTextures(const ViewScene& view, const std::vector<ViewNearMaterial>& nearby, long long used,
                                          const std::vector<std::size_t>& now) {
    const std::unordered_set<std::size_t> full(now.begin(), now.end());
    struct Wish {
        std::size_t material;
        double rank;
        bool kept;
    };
    std::vector<Wish> wishes;
    for (const ViewNearMaterial& entry : nearby) {
        if (entry.material >= view.materialTextures.size())
            continue;
        const auto& maps = view.materialTextures[entry.material];
        const bool kept = std::any_of(maps.begin(), maps.end(), [&](std::size_t i) { return full.count(i) != 0; });
        wishes.push_back({entry.material, kept ? entry.distance * kKeepFull : entry.distance, kept});
    }
    std::sort(wishes.begin(), wishes.end(), [](const Wish& a, const Wish& b) {
        if (a.rank != b.rank)
            return a.rank < b.rank;
        if (a.kept != b.kept)
            return a.kept;
        return a.material < b.material;
    });
    long long room = std::max(view.budget - used, view.budget - view.groupBudget);
    std::vector<std::size_t> out;
    std::unordered_set<std::size_t> taken;
    for (const Wish& wish : wishes) {
        for (const std::size_t i : view.materialTextures[wish.material]) {
            const ViewTexture& texture = view.textures[i];
            if (texture.display == texture.full || texture.fullSize > kLargestFullMap || taken.count(i))
                continue;
            const long long more = texture.fullBytes - texture.displayBytes;
            if (more > room)
                continue;
            room -= more;
            taken.insert(i);
            out.push_back(i);
        }
    }
    return out;
}

}

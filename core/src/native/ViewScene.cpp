#include "plynth/core/native/ViewScene.h"

#include "ViewWeathering.h"

#include "plynth/core/native/GlbReader.h"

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
#include <system_error>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace plynth {

namespace {

constexpr long long kInstanceBytes = 16 * 4 + 4 * 4; // a matrix and a tint in the instance table
constexpr std::size_t kMinLodTriangles = 200;
constexpr unsigned kTextureThreads = 4;               // threads that scale display textures when no count is asked for
constexpr double kFarFactor = 1.5;                    // the far version shows beyond this many building sizes
constexpr long long kDefaultBudget = 2LL * 1024 * 1024 * 1024;
constexpr long long kMostBudget = 5LL * 512 * 1024 * 1024;  // 2.5 GB: the view never plans for more, however much is free

// How much of the PC's free memory the view may use when no budget is given.
long long defaultBudget() {
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status))
        return std::min(static_cast<long long>(status.ullAvailPhys / 4), kMostBudget);
#endif
    return kDefaultBudget;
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

// The memory a mesh's buffers take on the GPU, the view LODs included.
long long bufferBytes(const NativeMesh& mesh, const std::vector<ViewLod>& lods) {
    long long bytes = static_cast<long long>(mesh.positions.size()) * 12 + static_cast<long long>(mesh.normals.size()) * 12 +
                      static_cast<long long>(mesh.tangents.size()) * 16 + static_cast<long long>(mesh.indices.size()) * 4 +
                      static_cast<long long>(mesh.weathering.size()) * 16;
    for (const auto& uv : mesh.uvs)
        bytes += static_cast<long long>(uv.size()) * 8;
    for (const auto& lod : lods)
        bytes += static_cast<long long>(lod.indices.size()) * 4;
    return bytes;
}

// Works out how the painted meshes show their weathering, from the materials the first batch of each mesh has.
void shadePaintedMeshes(ViewScene& view, const std::unordered_map<std::string, const NativeMaterial*>& materialByKey, unsigned threads,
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
                    materials.push_back(found != materialByKey.end() ? found->second : nullptr);
            }
        }
    }
    std::vector<std::array<float, 3>> means(materials.size(), std::array<float, 3>{0.5f, 0.5f, 0.5f});
    parallelFor(materials.size(), threads != 0 ? threads : kTextureThreads, stop, [&](std::size_t i) {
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

std::array<float, 16> toFloat(const NativeMatrix& m) {
    std::array<float, 16> out{};
    for (std::size_t i = 0; i < 16; ++i)
        out[i] = static_cast<float>(m[i]);
    return out;
}

std::string textureKey(const LibraryTexture& texture) {
    return texture.hash.empty() ? texture.file.generic_string() : texture.hash;
}

std::string textureKey(const ViewTexture& texture) {
    return texture.hash.empty() ? texture.full.generic_string() : texture.hash;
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
    view.budget = options.memoryBudget > 0 ? options.memoryBudget : defaultBudget();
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
    for (std::size_t i = 0; i < s.meshes.size(); ++i)
        view.meshes[i].bytes = bufferBytes(s.meshes[i], view.meshes[i].lods);

    std::unordered_map<std::string, std::string> slotKey;
    std::unordered_map<std::string, const NativeMaterial*> materialByKey;
    for (const auto& material : s.materials) {
        slotKey.emplace(material.slot, material.key);
        materialByKey.emplace(material.key, &material);
    }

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

    for (const auto& instance : s.instances) {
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
                auto it = slotKey.find(mesh.submeshes[i].slot);
                materials[i] = it != slotKey.end() ? it->second : mesh.submeshes[i].slot;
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
        state.meshes.insert(instance.mesh);
        ++state.instances;
        state.group.triangles += static_cast<long long>(mesh.indices.size() / 3);
    }

    // display textures: the ones the shown materials use, each once
    std::vector<std::string> textureKeys;
    std::unordered_map<std::string, std::size_t> textureIndex;
    std::unordered_map<std::string, std::pair<int, int>> textureDims;
    std::unordered_map<std::string, int> textureLongest;
    {
        std::unordered_set<std::string> used;
        for (const auto& state : states)
            used.insert(state.materials.begin(), state.materials.end());
        for (const auto& material : s.materials) {
            if (!used.count(material.key))
                continue;
            for (const auto& texture : material.textures) {
                const std::string key = textureKey(texture);
                if (textureIndex.count(key))
                    continue;
                textureIndex.emplace(key, view.textures.size());
                const auto dims = displayDimensions(texture, textureSize);
                textureDims.emplace(key, dims);
                textureLongest.emplace(key, longestSide(texture));
                ViewTexture made;
                made.hash = texture.hash;
                made.full = texture.file;
                made.display = texture.file;
                made.displaySize = std::max(dims.first, dims.second);
                made.fullSize = longestSide(texture);
                if (longestSide(texture) > textureSize && !options.textureCache.empty() && !texture.hash.empty())
                    made.display = options.textureCache / (texture.hash + "_" + std::to_string(textureSize) + ".png");
                view.textures.push_back(std::move(made));
            }
        }
    }
    // A big library map takes a quarter of a gigabyte to scale, so a few at a time keeps the peak low.
    parallelFor(view.textures.size(), options.threads != 0 ? options.threads : kTextureThreads, stop, [&](std::size_t i) {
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
    }

    auto textureBytes = [&](const NativeMaterial& material, std::unordered_set<std::string>& seen) {
        long long bytes = 0;
        for (const auto& texture : material.textures) {
            const std::string key = textureKey(texture);
            if (!seen.insert(key).second)
                continue;
            const auto dims = textureDims.find(key);
            if (dims == textureDims.end())
                continue;
            bytes += static_cast<long long>(dims->second.first) * dims->second.second * 4 * 4 / 3;
        }
        return bytes;
    };

    std::unordered_set<std::size_t> allMeshes;
    std::unordered_set<std::string> allTextures;
    for (auto& state : states) {
        if (state.batches.empty())
            continue;
        long long bytes = state.instances * kInstanceBytes;
        for (std::size_t mesh : state.meshes) {
            bytes += view.meshes[mesh].bytes;
            allMeshes.insert(mesh);
        }
        std::unordered_set<std::string> seen;
        for (const auto& key : state.materials) {
            const auto it = materialByKey.find(key);
            if (it != materialByKey.end())
                bytes += textureBytes(*it->second, seen);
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

    long long total = 0;
    for (const auto& group : view.groups)
        for (const auto& batch : group.batches)
            total += static_cast<long long>(batch.transforms.size()) * kInstanceBytes;
    for (std::size_t mesh : allMeshes)
        total += view.meshes[mesh].bytes;
    {
        std::unordered_set<std::string> seen;
        std::unordered_set<std::string> usedMaterials;
        for (const auto& group : view.groups)
            for (const auto& batch : group.batches)
                usedMaterials.insert(batch.materials.begin(), batch.materials.end());
        for (const auto& key : usedMaterials) {
            const auto it = materialByKey.find(key);
            if (it != materialByKey.end())
                total += textureBytes(*it->second, seen);
        }
    }
    view.bytes = total;
    if (view.bytes > view.budget) {
        view.warning = "This building needs about " + megabytes(view.bytes) + " to show in full, more than the view's budget of " +
                       megabytes(view.budget) + ". Rooms load nearest first while they fit, and the rest stay unloaded until you go inside or cut to a floor.";
    }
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
    for (std::size_t i = 0; i < view.groups.size(); ++i) {
        const auto kind = view.groups[i].kind;
        if (kind == ViewGroupKind::Shell || kind == ViewGroupKind::Site) {
            out.push_back(i);
            used += view.groups[i].bytes;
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
        if (cut || inside) {
            out.push_back(i);
            used += view.groups[i].bytes;
        } else {
            optional.push_back(i);
        }
    }
    // Close to the building the rooms behind the glass are wanted too, nearest floors first while the budget allows.
    const bool wantsInterior = insideBuilding || camera.cutFloor.has_value() || (!box.empty() && farDistance <= kFarFactor * std::max(buildingSize, 1.0));
    if (!wantsInterior)
        optional.clear();
    std::stable_sort(optional.begin(), optional.end(), [&](std::size_t a, std::size_t b) {
        return std::abs(floorMiddle(view.groups[a].floor) - camera.position.z) <
               std::abs(floorMiddle(view.groups[b].floor) - camera.position.z);
    });
    for (std::size_t i : optional) {
        if (used + view.groups[i].bytes > view.budget)
            break;
        out.push_back(i);
        used += view.groups[i].bytes;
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

}

#include "plynth/core/native/NativeLods.h"

#include "../../Sha1.h"
#include "../KeptWork.h"
#include "ExportState.h"
#include "StepKit.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/SceneMaterials.h"

#include <meshoptimizer.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <thread>

namespace plynth {

namespace {

constexpr int kLodsOrder = 100;
constexpr std::size_t kMinTriangles = 60;
constexpr double kMinGain = 0.85;
constexpr std::size_t kPlainMinTriangles = 200;
constexpr float kTargetError = 0.1f;
constexpr std::size_t kKeptTriangles = 5000; // a smaller mesh gets its levels faster than they are looked up

// The share of triangles each LOD keeps, nearest first: a mesh under 60 triangles gets none, up to 500 one, up to
// 2000 two and larger ones three, never more than limit.
std::vector<double> lodRatios(std::size_t triangles, int limit) {
    std::vector<double> ratios;
    if (triangles >= 2000) {
        ratios = {0.5, 0.25, 0.1};
    } else if (triangles >= 500) {
        ratios = {0.5, 0.2};
    } else if (triangles >= kMinTriangles) {
        ratios = {0.5};
    }
    if (limit >= 0 && static_cast<std::size_t>(limit) < ratios.size()) {
        ratios.resize(static_cast<std::size_t>(limit));
    }
    return ratios;
}

// The share of triangles each level of a plain export keeps: a half and a quarter from 200 triangles on.
std::vector<double> plainRatios(std::size_t triangles) {
    if (triangles < kPlainMinTriangles) {
        return {};
    }
    return {0.5, 0.25};
}

struct Result {
    std::vector<NativeLod> levels;
    NativeLodEntry entry;
    bool mixed = false;
    std::string file; // the name its levels are kept under, for a large mesh
};

// The bytes of a mesh's levels for their file.
std::string packLevels(const std::vector<NativeLod>& levels) {
    keptwork::Packer out;
    out.value(static_cast<std::uint64_t>(levels.size()));
    for (const NativeLod& lod : levels) {
        out.value(lod.error);
        out.list(lod.indices);
        out.value(static_cast<std::uint64_t>(lod.submeshes.size()));
        for (const NativeSubmesh& sub : lod.submeshes) {
            out.value(sub.firstIndex);
            out.value(sub.indexCount);
            out.text(sub.slot);
        }
    }
    return std::move(out.bytes);
}

// The levels an earlier export kept, or nothing when there are none or the file is damaged.
std::optional<std::vector<NativeLod>> keptLevels(const std::filesystem::path& file, const std::string& key) {
    const std::optional<std::string> bytes = keptwork::readKept(file, key);
    if (!bytes) return std::nullopt;
    keptwork::Unpacker in(*bytes);
    std::vector<NativeLod> levels;
    const std::uint64_t count = in.value<std::uint64_t>();
    for (std::uint64_t i = 0; in.good && i < count; ++i) {
        NativeLod lod;
        lod.error = in.value<float>();
        lod.indices = in.list<std::uint32_t>();
        const std::uint64_t subs = in.value<std::uint64_t>();
        for (std::uint64_t s = 0; in.good && s < subs; ++s) {
            NativeSubmesh sub;
            sub.firstIndex = in.value<std::uint32_t>();
            sub.indexCount = in.value<std::uint32_t>();
            sub.slot = in.text();
            lod.submeshes.push_back(std::move(sub));
        }
        levels.push_back(std::move(lod));
    }
    if (!in.finished()) return std::nullopt;
    return levels;
}

// Simplifies one mesh to a share of its triangles, each slot run on its own with its border locked so no crack opens
// between slots.
NativeLod simplified(const NativeMesh& mesh, double ratio) {
    NativeLod lod;
    const bool hasUv = !mesh.uvs.empty() && mesh.uvs[0].size() == mesh.positions.size();
    std::vector<float> attributes;
    std::vector<float> weights;
    std::size_t stride = 0;
    if (hasUv) {
        stride += 2;
        weights.insert(weights.end(), {1.0f, 1.0f});
    }
    const bool hasNormal = mesh.normals.size() == mesh.positions.size();
    if (hasNormal) {
        stride += 3;
        weights.insert(weights.end(), {0.5f, 0.5f, 0.5f});
    }
    if (stride != 0) {
        attributes.reserve(mesh.positions.size() * stride);
        for (std::size_t v = 0; v < mesh.positions.size(); ++v) {
            if (hasUv) {
                attributes.push_back(mesh.uvs[0][v].x);
                attributes.push_back(mesh.uvs[0][v].y);
            }
            if (hasNormal) {
                attributes.push_back(mesh.normals[v].x);
                attributes.push_back(mesh.normals[v].y);
                attributes.push_back(mesh.normals[v].z);
            }
        }
    }
    float worst = 0.0f;
    for (const NativeSubmesh& sub : mesh.submeshes) {
        NativeSubmesh out;
        out.slot = sub.slot;
        out.firstIndex = static_cast<std::uint32_t>(lod.indices.size());
        const std::size_t count = sub.indexCount;
        const std::size_t target = std::max<std::size_t>(3, static_cast<std::size_t>(std::llround(count * ratio / 3.0)) * 3);
        if (count < 12 || target >= count) {
            lod.indices.insert(lod.indices.end(), mesh.indices.begin() + sub.firstIndex,
                               mesh.indices.begin() + sub.firstIndex + count);
        } else {
            std::vector<unsigned int> dst(count);
            float error = 0.0f;
            const std::size_t made = meshopt_simplifyWithAttributes(
                dst.data(), mesh.indices.data() + sub.firstIndex, count, &mesh.positions[0].x, mesh.positions.size(),
                sizeof(Float3), attributes.empty() ? nullptr : attributes.data(), stride * sizeof(float),
                weights.empty() ? nullptr : weights.data(), stride, nullptr, target, kTargetError,
                meshopt_SimplifyLockBorder, &error);
            lod.indices.insert(lod.indices.end(), dst.begin(), dst.begin() + static_cast<std::ptrdiff_t>(made));
            worst = std::max(worst, error);
        }
        out.indexCount = static_cast<std::uint32_t>(lod.indices.size()) - out.firstIndex;
        if (out.indexCount > 0) {
            lod.submeshes.push_back(std::move(out));
        }
    }
    lod.error = worst;
    return lod;
}

Result makeLevels(const NativeScene& scene, const SceneMaterials& shown, std::size_t index, const std::set<std::string>& kinds,
                  const NativeExportShaping& shaping, const std::filesystem::path& kept) {
    Result result;
    const NativeMesh& mesh = scene.meshes[index];
    const std::size_t total = mesh.indices.size() / 3;
    std::size_t clear = 0;
    for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
        if (mesh.translucent || shown.seesThrough(shown.ofMesh(index, s))) {
            clear += mesh.submeshes[s].indexCount / 3;
        }
    }
    std::string kind = "solid";
    if (total > 0 && clear >= total) {
        kind = "translucent";
    } else if (clear > 0) {
        kind = "mixed";
    } else if (!kinds.empty() && std::all_of(kinds.begin(), kinds.end(), [](const std::string& k) {
                   return k == "item" || k == "dressing";
               })) {
        kind = "furniture";
    }
    result.entry.mesh = mesh.name;
    result.entry.kind = kind;
    if (kind == "mixed") {
        result.mixed = true;
        return result;
    }
    const bool wants = shaping.plainLods ? kind != "translucent" && kinds.count("decal") == 0
                                         : (kind == "translucent" || !shaping.nanite) && shaping.lodCount > 0;
    if (!wants) {
        return result;
    }
    result.entry.triangles.push_back(static_cast<long long>(total));
    const std::vector<double> ratios = shaping.plainLods ? plainRatios(total) : lodRatios(total, shaping.lodCount);
    std::string key;
    if (!kept.empty() && !mesh.hash.empty() && total >= kKeptTriangles) {
        keptwork::Packer inputs;
        inputs.text("levels 1");
        inputs.text(mesh.hash);
        inputs.list(ratios);
        key = std::move(inputs.bytes);
        result.file = sha1Hex(key) + ".bin";
        if (std::optional<std::vector<NativeLod>> before = keptLevels(kept / result.file, key)) {
            result.levels = std::move(*before);
            for (const NativeLod& lod : result.levels) result.entry.triangles.push_back(static_cast<long long>(lod.indices.size() / 3));
            return result;
        }
    }
    std::size_t previous = total;
    for (double ratio : ratios) {
        NativeLod lod = simplified(mesh, ratio);
        const std::size_t count = lod.indices.size() / 3;
        if (count == 0 || static_cast<double>(count) > static_cast<double>(previous) * kMinGain) {
            break;
        }
        previous = count;
        result.entry.triangles.push_back(static_cast<long long>(count));
        result.levels.push_back(std::move(lod));
    }
    if (!key.empty()) keptwork::writeKept(kept / result.file, key, packLevels(result.levels));
    return result;
}

}

NativeLodReport makeNativeLods(NativeScene& scene, const NativeExportShaping& shaping, unsigned threads,
                               const std::filesystem::path& kept) {
    NativeLodReport report;
    std::vector<std::set<std::string>> kinds(scene.meshes.size());
    for (const NativeInstance& i : scene.instances) {
        if (i.mesh < kinds.size()) {
            kinds[i.mesh].insert(i.kind);
        }
    }
    for (NativeMesh& m : scene.meshes) {
        m.lods.clear();
    }
    const SceneMaterials shown(scene);
    std::vector<Result> results(scene.meshes.size());
    unsigned count = threads != 0 ? threads : std::max(1u, std::thread::hardware_concurrency());
    count = std::max(1u, std::min<unsigned>(count, static_cast<unsigned>(std::max<std::size_t>(1, scene.meshes.size()))));
    std::atomic<std::size_t> next{0};
    auto work = [&]() {
        while (true) {
            const std::size_t k = next.fetch_add(1);
            if (k >= scene.meshes.size()) {
                return;
            }
            const NativeMesh& m = scene.meshes[k];
            if (m.indices.empty() || m.name.empty()) {
                continue;
            }
            results[k] = makeLevels(scene, shown, k, kinds[k], shaping, kept);
        }
    };
    std::vector<std::thread> pool;
    for (unsigned t = 1; t < count; ++t) {
        pool.emplace_back(work);
    }
    work();
    for (std::thread& t : pool) {
        t.join();
    }
    for (std::size_t k = 0; k < scene.meshes.size(); ++k) {
        Result& r = results[k];
        if (r.mixed) {
            report.mixed.push_back(scene.meshes[k].name);
        }
        if (r.levels.empty()) {
            continue;
        }
        report.meshes += 1;
        report.levels += static_cast<int>(r.levels.size());
        report.entries.push_back(std::move(r.entry));
        scene.meshes[k].lods = std::move(r.levels);
        setMeshHash(scene.meshes[k]);
    }
    // Levels of meshes this export no longer has go.
    if (!kept.empty()) {
        std::set<std::string> files;
        for (const Result& r : results) files.insert(r.file);
        std::error_code ec;
        std::vector<std::filesystem::path> gone;
        for (std::filesystem::directory_iterator it(kept, ec), end; !ec && it != end; it.increment(ec)) {
            if (files.count(pathToUtf8(it->path().filename())) == 0) gone.push_back(it->path());
        }
        for (const std::filesystem::path& file : gone) std::filesystem::remove(file, ec);
    }
    std::sort(report.entries.begin(), report.entries.end(),
              [](const NativeLodEntry& a, const NativeLodEntry& b) { return a.mesh < b.mesh; });
    std::sort(report.mixed.begin(), report.mixed.end());
    return report;
}

namespace {

class LodsStep final : public NativeStep {
public:
    std::string_view id() const override { return "lods"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return kLodsOrder; }

    Status run(NativeBuildContext& context) const override {
        const NativeExportShaping& shaping = context.shaping;
        if (!shaping.lods) {
            return {};
        }
        const nativeexport::State* state = nativeexport::g_state;
        const bool keeps = state != nullptr && !state->work.empty();
        makeNativeLods(context.scene, shaping, context.input != nullptr ? context.input->threads : 0u,
                       keeps ? state->work / "kept" / (state->link ? "levels-link" : "levels-plain") : std::filesystem::path());
        return {};
    }
};

const NativeStepRegistrar kLodsRegistrar(std::make_unique<LodsStep>());

}

}

#include "plynth/core/native/NativeLods.h"

#include "StepKit.h"

#include <meshoptimizer.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <set>
#include <thread>

namespace plynth {

namespace {

constexpr int kLodsOrder = 100;
constexpr std::size_t kMinTriangles = 60;
constexpr double kMinGain = 0.85;
constexpr std::size_t kPlainMinTriangles = 200;
constexpr float kTargetError = 0.1f;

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

bool seesThrough(const NativeScene& scene, const std::string& slot) {
    for (const NativeMaterial& m : scene.materials) {
        if (m.slot == slot) {
            return m.alpha == NativeAlpha::Blend;
        }
    }
    return false;
}

struct Result {
    std::vector<NativeLod> levels;
    NativeLodEntry entry;
    bool mixed = false;
};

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

Result makeLevels(const NativeScene& scene, const NativeMesh& mesh, const std::set<std::string>& kinds,
                  const NativeExportShaping& shaping) {
    Result result;
    const std::size_t total = mesh.indices.size() / 3;
    std::size_t clear = 0;
    for (const NativeSubmesh& sub : mesh.submeshes) {
        if (mesh.translucent || seesThrough(scene, sub.slot)) {
            clear += sub.indexCount / 3;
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
    std::size_t previous = total;
    result.entry.triangles.push_back(static_cast<long long>(total));
    for (double ratio : shaping.plainLods ? plainRatios(total) : lodRatios(total, shaping.lodCount)) {
        NativeLod lod = simplified(mesh, ratio);
        const std::size_t count = lod.indices.size() / 3;
        if (count == 0 || static_cast<double>(count) > static_cast<double>(previous) * kMinGain) {
            break;
        }
        previous = count;
        result.entry.triangles.push_back(static_cast<long long>(count));
        result.levels.push_back(std::move(lod));
    }
    return result;
}

}

NativeLodReport makeNativeLods(NativeScene& scene, const NativeExportShaping& shaping, unsigned threads) {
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
            results[k] = makeLevels(scene, m, kinds[k], shaping);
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
        makeNativeLods(context.scene, shaping, context.input != nullptr ? context.input->threads : 0u);
        return {};
    }
};

const NativeStepRegistrar kLodsRegistrar(std::make_unique<LodsStep>());

}

}

#include "plynth/core/native/NativeLods.h"

#include "FillKit.h"
#include "StepKit.h"

#include <meshoptimizer.h>

#include <map>
#include <tuple>

#include <algorithm>
#include <cmath>
#include <set>

namespace plynth {

namespace {

constexpr int kFarOrder = 200;
constexpr double kUndersideHeight = 0.05;
constexpr double kUndersideNormal = -0.9;
constexpr int kMaxTries = 4;
constexpr double kBackPlaneMax = 60.0;
constexpr std::string_view kBackSlot = "Window_Back";

bool isSourceKind(const std::string& kind) {
    static const char* const kinds[] = {"walls", "floor", "ceiling", "slab", "roof", "door", "window"};
    for (const char* k : kinds) {
        if (kind == k) {
            return true;
        }
    }
    return false;
}

// One world space piece of the far mesh: corners of every triangle, with UV and normal, per slot.
struct FarRun {
    std::string slot;
    std::vector<Float3> positions;
    std::vector<Float3> normals;
    std::vector<Float2> uvs;
    std::vector<std::uint32_t> indices; // index into the run's own vertices
};

struct FarMesh {
    std::vector<FarRun> runs;
    bool hasUv = false;

    FarRun& run(const std::string& slot) {
        for (FarRun& r : runs) {
            if (r.slot == slot) {
                return r;
            }
        }
        runs.push_back(FarRun{slot, {}, {}, {}, {}});
        return runs.back();
    }
};

Vec3 apply(const NativeMatrix& m, Vec3 p) {
    return {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
            m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
}

Vec3 rotate(const NativeMatrix& m, Vec3 p) {
    return {m[0] * p.x + m[4] * p.y + m[8] * p.z, m[1] * p.x + m[5] * p.y + m[9] * p.z, m[2] * p.x + m[6] * p.y + m[10] * p.z};
}

double determinant(const NativeMatrix& m) {
    return m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]);
}

void addCorner(FarRun& run, Vec3 p, Vec3 n, Float2 uv, bool hasUv) {
    run.indices.push_back(static_cast<std::uint32_t>(run.positions.size()));
    run.positions.push_back(nativekit::toFloat(p));
    run.normals.push_back(nativekit::toFloat(n));
    if (hasUv) {
        run.uvs.push_back(uv);
    }
}

// A flat plane for every opening, so a window shows a flat back where the room was. Double sided, in the opening's
// own box at the middle of the wall.
void addBackPlanes(FarMesh& far, const BuildPlan& plan) {
    for (const FloorBuild& floor : plan.floors) {
        for (const OpeningBuild& o : floor.openings) {
            if (o.uncut || o.ruined || o.outline.size() < 3) {
                continue;
            }
            nativefill::Place place;
            place.cx = o.centre.x;
            place.cy = o.centre.y;
            place.tx = o.tangent.x;
            place.ty = o.tangent.y;
            place.rx = o.right.x;
            place.ry = o.right.y;
            place.z0 = floor.elevation + o.sill;
            place.sill = o.sill;
            place.shear = o.shear;
            nativefill::Bounds b = nativefill::boundsOf(o.outline);
            if ((b.u1 - b.u0) * (b.v1 - b.v0) > kBackPlaneMax) {
                continue;
            }
            FarRun& run = far.run(std::string(kBackSlot));
            for (const nativekit::Tri& t : nativekit::triangulate({o.outline})) {
                const Vec3 a = place(o.outline[t[0]].x, o.outline[t[0]].y, 0.0);
                const Vec3 c = place(o.outline[t[1]].x, o.outline[t[1]].y, 0.0);
                const Vec3 d = place(o.outline[t[2]].x, o.outline[t[2]].y, 0.0);
                const Vec3 n = nativekit::triangleNormal(a, c, d);
                for (int side = 0; side < 2; ++side) {
                    const Vec3 nn = side == 0 ? n : n * -1.0;
                    const Vec3 p[3] = {a, side == 0 ? c : d, side == 0 ? d : c};
                    for (const Vec3& q : p) {
                        addCorner(run, q, nn, Float2{}, far.hasUv);
                    }
                }
            }
        }
    }
}

}

long long makeNativeFarMesh(NativeScene& scene, const BuildPlan* plan, const NativeExportShaping& shaping) {
    FarMesh far;
    for (const NativeMesh& m : scene.meshes) {
        if (!m.uvs.empty() && m.uvs[0].size() == m.positions.size()) {
            far.hasUv = true;
            break;
        }
    }
    double lowest = 1e300;
    for (const NativeInstance& instance : scene.instances) {
        if (!isSourceKind(instance.kind) || instance.interior || instance.mesh >= scene.meshes.size()) {
            continue;
        }
        const NativeMesh& mesh = scene.meshes[instance.mesh];
        const bool flip = determinant(instance.transform) < 0.0;
        const bool hasUv = !mesh.uvs.empty() && mesh.uvs[0].size() == mesh.positions.size();
        for (const NativeSubmesh& sub : mesh.submeshes) {
            FarRun& run = far.run(sub.slot);
            for (std::uint32_t k = sub.firstIndex; k + 2 < sub.firstIndex + sub.indexCount; k += 3) {
                std::uint32_t order[3] = {k, k + 1, k + 2};
                if (flip) {
                    std::swap(order[1], order[2]);
                }
                Vec3 p[3];
                for (int c = 0; c < 3; ++c) {
                    p[c] = apply(instance.transform, nativekit::toVec(mesh.positions[mesh.indices[order[c]]]));
                    lowest = std::min(lowest, p[c].z);
                }
                const Vec3 n = nativekit::triangleNormal(p[0], p[1], p[2]);
                for (int c = 0; c < 3; ++c) {
                    const std::uint32_t source = mesh.indices[order[c]];
                    addCorner(run, p[c], n, hasUv ? mesh.uvs[0][source] : Float2{}, far.hasUv);
                }
            }
        }
    }
    if (plan != nullptr) {
        addBackPlanes(far, *plan);
    }
    // The underside, which nobody sees from far away, goes.
    std::size_t total = 0;
    for (FarRun& run : far.runs) {
        FarRun kept;
        kept.slot = run.slot;
        for (std::size_t k = 0; k + 2 < run.positions.size(); k += 3) {
            const Vec3 a = nativekit::toVec(run.positions[k]);
            const Vec3 b = nativekit::toVec(run.positions[k + 1]);
            const Vec3 c = nativekit::toVec(run.positions[k + 2]);
            const Vec3 n = nativekit::triangleNormal(a, b, c);
            if (n.z < kUndersideNormal && a.z - lowest < kUndersideHeight && b.z - lowest < kUndersideHeight &&
                c.z - lowest < kUndersideHeight) {
                continue;
            }
            for (std::size_t c2 = 0; c2 < 3; ++c2) {
                kept.indices.push_back(static_cast<std::uint32_t>(kept.positions.size()));
                kept.positions.push_back(run.positions[k + c2]);
                kept.normals.push_back(run.normals[k + c2]);
                if (far.hasUv) {
                    kept.uvs.push_back(run.uvs[k + c2]);
                }
            }
        }
        run = std::move(kept);
        total += run.indices.size() / 3;
    }
    if (total == 0) {
        return 0;
    }
    // One mesh from the runs, then simplified a run at a time with borders locked until it fits.
    NativeMesh mesh;
    mesh.name = "SM_" + shaping.stem + "_Far";
    if (far.hasUv) {
        mesh.uvs.emplace_back();
    }
    std::vector<std::vector<std::uint32_t>> runIndices;
    for (const FarRun& run : far.runs) {
        const auto base = static_cast<std::uint32_t>(mesh.positions.size());
        mesh.positions.insert(mesh.positions.end(), run.positions.begin(), run.positions.end());
        mesh.normals.insert(mesh.normals.end(), run.normals.begin(), run.normals.end());
        if (far.hasUv) {
            mesh.uvs[0].insert(mesh.uvs[0].end(), run.uvs.begin(), run.uvs.end());
        }
        std::vector<std::uint32_t> idx;
        for (std::uint32_t i : run.indices) {
            idx.push_back(base + i);
        }
        runIndices.push_back(std::move(idx));
    }
    // The runs hold every triangle with its own three vertices, so nothing is joined and the simplifier could collapse
    // nothing. Corners at one place with one UV become one vertex first (the first one's normal stays).
    {
        std::map<std::tuple<float, float, float, float, float>, std::uint32_t> joined;
        std::vector<std::uint32_t> remap(mesh.positions.size());
        NativeMesh welded;
        if (far.hasUv) {
            welded.uvs.emplace_back();
        }
        for (std::size_t v = 0; v < mesh.positions.size(); ++v) {
            const Float3 p = mesh.positions[v];
            const Float2 uv = far.hasUv ? mesh.uvs[0][v] : Float2{};
            const auto found = joined.emplace(std::make_tuple(p.x, p.y, p.z, uv.x, uv.y), static_cast<std::uint32_t>(welded.positions.size()));
            if (found.second) {
                welded.positions.push_back(p);
                welded.normals.push_back(mesh.normals[v]);
                if (far.hasUv) {
                    welded.uvs[0].push_back(uv);
                }
            }
            remap[v] = found.first->second;
        }
        for (auto& idx : runIndices) {
            for (std::uint32_t& i : idx) {
                i = remap[i];
            }
        }
        welded.name = mesh.name;
        mesh = std::move(welded);
    }
    const std::size_t wanted = static_cast<std::size_t>(std::max(shaping.farBudget.triangles, 1));
    double ratio = total <= wanted ? 1.0 : std::max(static_cast<double>(wanted) / static_cast<double>(total), 0.001);
    std::vector<std::vector<std::uint32_t>> best = runIndices;
    for (int attempt = 0; attempt < kMaxTries && ratio < 1.0; ++attempt) {
        std::vector<std::vector<std::uint32_t>> made;
        std::size_t produced = 0;
        for (const auto& idx : runIndices) {
            std::vector<unsigned int> dst(idx.size());
            const std::size_t target = std::max<std::size_t>(3, static_cast<std::size_t>(std::llround(idx.size() * ratio / 3.0)) * 3);
            std::size_t n = idx.size();
            if (idx.size() > 12 && target < idx.size()) {
                float error = 0.0f;
                n = meshopt_simplify(dst.data(), idx.data(), idx.size(), &mesh.positions[0].x, mesh.positions.size(),
                                     sizeof(Float3), target, 0.2f, meshopt_SimplifyLockBorder, &error);
                made.emplace_back(dst.begin(), dst.begin() + static_cast<std::ptrdiff_t>(n));
            } else {
                made.push_back(idx);
            }
            produced += made.back().size() / 3;
        }
        best = std::move(made);
        if (produced <= wanted || ratio <= 0.001) {
            break;
        }
        ratio = std::max(ratio * (static_cast<double>(wanted) / static_cast<double>(produced)) * 0.95, 0.001);
    }
    for (std::size_t r = 0; r < far.runs.size(); ++r) {
        if (best[r].empty()) {
            continue;
        }
        NativeSubmesh sub;
        sub.slot = far.runs[r].slot;
        sub.firstIndex = static_cast<std::uint32_t>(mesh.indices.size());
        mesh.indices.insert(mesh.indices.end(), best[r].begin(), best[r].end());
        sub.indexCount = static_cast<std::uint32_t>(best[r].size());
        mesh.submeshes.push_back(std::move(sub));
    }
    nativekit::computeBounds(mesh);
    setMeshHash(mesh);
    const long long triangles = meshTriangles(mesh);
    NativeInstance instance;
    instance.mesh = addSceneMesh(scene, std::move(mesh));
    instance.object = shaping.stem + "_Far";
    instance.kind = "far";
    instance.group = "far";
    instance.minDistance = shaping.farBudget.distance;
    scene.instances.push_back(std::move(instance));
    return triangles;
}

namespace {

class FarProxyStep final : public NativeStep {
public:
    std::string_view id() const override { return "far_proxy"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return kFarOrder; }

    Status run(NativeBuildContext& context) const override {
        const NativeExportShaping& shaping = context.shaping;
        if (!shaping.farMesh || !shaping.farBudget.enabled) {
            return {};
        }
        makeNativeFarMesh(context.scene, context.input != nullptr ? context.input->plan : nullptr, shaping);
        return {};
    }
};

const NativeStepRegistrar kFarRegistrar(std::make_unique<FarProxyStep>());

}

}

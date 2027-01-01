#include "Normals.h"

#include "StepKit.h"
#include "Topology.h"

#include "plynth/core/LookSettings.h"
#include "plynth/core/Project.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numeric>
#include <thread>
#include <unordered_map>

namespace plynth {

namespace nativekit {

namespace {

constexpr double kSharpCos = 0.8660254037844387; // faces meeting at more than 30 degrees stay hard
constexpr double kCurveCos = 0.9396926207859084; // the segments of a curved wall meet at less than 20 degrees
constexpr double kOnFace = 2e-3;                  // metres a point may lie off the wall face it belongs to

struct PairHash {
    std::size_t operator()(const std::pair<std::uint32_t, std::uint32_t>& p) const {
        return (static_cast<std::size_t>(p.first) << 32) ^ p.second;
    }
};

std::uint32_t root(std::vector<std::uint32_t>& parent, std::uint32_t i) {
    while (parent[i] != i) {
        parent[i] = parent[parent[i]];
        i = parent[i];
    }
    return i;
}

struct CornerKey {
    std::uint32_t point;
    long long nx, ny, nz;
    long long u, v;

    bool operator==(const CornerKey&) const = default;
};

struct CornerHash {
    std::size_t operator()(const CornerKey& k) const {
        std::size_t h = k.point;
        for (long long x : {k.nx, k.ny, k.nz, k.u, k.v}) {
            h = h * 1000003u ^ std::hash<long long>()(x);
        }
        return h;
    }
};

// One side face of a curved wall: its foot and its top, seen from above.
struct CurvedFace {
    Vec2 a, b;           // the ends at the foot
    Vec2 slopeA, slopeB; // how far each end moves for every metre up
    double foot = 0.0;
    double top = 0.0;
};

// The side faces of a floor's curved walls: the edges of one side of a wall that bend slightly from one to the next.
std::vector<CurvedFace> curvedFaces(const FloorBuild& floor) {
    std::vector<CurvedFace> out;
    for (const WallSolid& solid : floor.wallSolids) {
        const auto add = [&](const WallRing& ring) {
            const std::size_t n = ring.points.size();
            if (n < 3 || ring.edges.size() != n) {
                return;
            }
            const auto direction = [&](std::size_t i) {
                const Vec2 p = ring.points[i];
                const Vec2 q = ring.points[(i + 1) % n];
                const double size = std::hypot(q.x - p.x, q.y - p.y);
                return size > 0.0 ? Vec2{(q.x - p.x) / size, (q.y - p.y) / size} : Vec2{};
            };
            const auto bends = [&](std::size_t i, std::size_t j) {
                if (ring.edges[i].wall != ring.edges[j].wall || ring.edges[i].side != ring.edges[j].side) {
                    return false;
                }
                const Vec2 u = direction(i);
                const Vec2 v = direction(j);
                return u.x * v.x + u.y * v.y > kCurveCos && std::abs(u.x * v.y - u.y * v.x) > 1e-4;
            };
            for (std::size_t i = 0; i < n; ++i) {
                if (!ring.edges[i].side || !(bends(i, (i + 1) % n) || bends(i, (i + n - 1) % n))) {
                    continue;
                }
                const std::size_t j = (i + 1) % n;
                CurvedFace face;
                face.a = ring.points[i];
                face.b = ring.points[j];
                if (ring.slope.size() == n) {
                    face.slopeA = ring.slope[i];
                    face.slopeB = ring.slope[j];
                }
                face.foot = floor.elevation + solid.bottom;
                face.top = floor.elevation + solid.height;
                out.push_back(face);
            }
        };
        add(solid.outline);
        for (const WallRing& hole : solid.holes) {
            add(hole);
        }
    }
    return out;
}

// True when a point lies on a side face.
bool liesOn(const CurvedFace& face, Vec3 p) {
    if (p.z < face.foot - kOnFace || p.z > face.top + kOnFace) {
        return false;
    }
    const double up = p.z - face.foot;
    const Vec2 a{face.a.x + face.slopeA.x * up, face.a.y + face.slopeA.y * up};
    const Vec2 b{face.b.x + face.slopeB.x * up, face.b.y + face.slopeB.y * up};
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double size = std::hypot(dx, dy);
    if (size < 1e-9) {
        return false;
    }
    const double along = ((p.x - a.x) * dx + (p.y - a.y) * dy) / size;
    const double off = std::abs((p.x - a.x) * dy - (p.y - a.y) * dx) / size;
    return off < kOnFace && along > -kOnFace && along < size + kOnFace;
}

// The angle of a triangle's corner at a, in radians.
double cornerAngle(Vec3 a, Vec3 b, Vec3 c) {
    return std::acos(std::clamp(dot(normalized(b - a), normalized(c - a)), -1.0, 1.0));
}

// Sets the normals of a mesh: at each corner the faces joined by soft edges are added, with their areas as weights, or
// with the angle they have at the corner, which does not depend on how a face is cut into triangles. soft says whether
// the edge between two triangles is one. Corners that end up equal are shared again.
template <typename Soft>
void groupNormals(NativeMesh& mesh, const Topology& topo, bool byAngle, const Soft& soft) {
    const std::size_t triCount = topo.tris.size();
    std::vector<std::uint32_t> parent(triCount * 3);
    std::iota(parent.begin(), parent.end(), 0u);
    std::unordered_map<std::pair<std::uint32_t, std::uint32_t>, std::vector<std::uint32_t>, PairHash> edges;
    for (std::size_t k = 0; k < triCount; ++k) {
        for (int c = 0; c < 3; ++c) {
            const std::uint32_t a = topo.tris[k][c];
            const std::uint32_t b = topo.tris[k][(c + 1) % 3];
            if (a != b) {
                edges[{std::min(a, b), std::max(a, b)}].push_back(static_cast<std::uint32_t>(k));
            }
        }
    }
    auto cornerAt = [&](std::uint32_t tri, std::uint32_t point) {
        for (std::uint32_t c = 0; c < 3; ++c) {
            if (topo.tris[tri][c] == point) {
                return tri * 3 + c;
            }
        }
        return tri * 3;
    };
    for (const auto& [edge, list] : edges) {
        if (list.size() != 2) {
            continue;
        }
        const std::uint32_t t1 = list[0];
        const std::uint32_t t2 = list[1];
        if (!soft(t1, t2)) {
            continue;
        }
        for (std::uint32_t p : {edge.first, edge.second}) {
            parent[root(parent, cornerAt(t1, p))] = root(parent, cornerAt(t2, p));
        }
    }
    std::vector<Vec3> sum(triCount * 3);
    for (std::size_t k = 0; k < triCount; ++k) {
        const Vec3 a = topo.points[topo.tris[k][0]];
        const Vec3 b = topo.points[topo.tris[k][1]];
        const Vec3 c = topo.points[topo.tris[k][2]];
        const Vec3 areaNormal = cross(b - a, c - a) * 0.5;
        const Vec3 p[3] = {a, b, c};
        for (int c2 = 0; c2 < 3; ++c2) {
            const std::uint32_t r = root(parent, static_cast<std::uint32_t>(k * 3 + c2));
            sum[r] = sum[r] + (byAngle ? topo.normals[k] * cornerAngle(p[c2], p[(c2 + 1) % 3], p[(c2 + 2) % 3]) : areaNormal);
        }
    }
    const bool hasUv = !mesh.uvs.empty() && mesh.uvs[0].size() == mesh.positions.size();
    NativeMesh out;
    out.name = mesh.name;
    out.submeshes = mesh.submeshes;
    out.collision = mesh.collision;
    out.hulls = mesh.hulls;
    out.translucent = mesh.translucent;
    out.lods = mesh.lods;
    out.uvs.resize(mesh.uvs.size());
    std::unordered_map<CornerKey, std::uint32_t, CornerHash> shared;
    for (std::size_t i = 0; i < mesh.indices.size(); ++i) {
        const std::uint32_t source = mesh.indices[i];
        const std::size_t tri = i / 3;
        const std::uint32_t r = root(parent, static_cast<std::uint32_t>(i));
        Vec3 n = normalized(sum[r]);
        if (length(n) < 0.5) {
            n = topo.normals[tri];
        }
        const Float2 uv = hasUv ? mesh.uvs[0][source] : Float2{};
        const CornerKey key{topo.weld[source], std::llround(n.x * 1e5), std::llround(n.y * 1e5), std::llround(n.z * 1e5),
                            std::llround(static_cast<double>(uv.x) * 1e5), std::llround(static_cast<double>(uv.y) * 1e5)};
        auto it = shared.find(key);
        bool secondUvSame = true;
        if (it != shared.end()) {
            for (std::size_t s = 1; s < mesh.uvs.size(); ++s) {
                if (mesh.uvs[s].size() == mesh.positions.size() && !(out.uvs[s][it->second] == mesh.uvs[s][source])) {
                    secondUvSame = false;
                }
            }
        }
        if (it == shared.end() || !secondUvSame) {
            const auto index = static_cast<std::uint32_t>(out.positions.size());
            out.positions.push_back(mesh.positions[source]);
            out.normals.push_back(toFloat(n));
            if (!mesh.tangents.empty()) {
                out.tangents.push_back(mesh.tangents[source]);
            }
            for (std::size_t s = 0; s < mesh.uvs.size(); ++s) {
                if (mesh.uvs[s].size() == mesh.positions.size()) {
                    out.uvs[s].push_back(mesh.uvs[s][source]);
                }
            }
            if (it == shared.end()) {
                it = shared.emplace(key, index).first;
            } else {
                it->second = index;
            }
        }
        out.indices.push_back(it->second);
    }
    out.boundsMin = mesh.boundsMin;
    out.boundsMax = mesh.boundsMax;
    mesh = std::move(out);
}

}

void weightedNormals(NativeMesh& mesh) {
    if (mesh.indices.size() < 3) {
        return;
    }
    const Topology topo = makeTopology(mesh);
    groupNormals(mesh, topo, false, [&](std::uint32_t a, std::uint32_t b) { return dot(topo.normals[a], topo.normals[b]) >= kSharpCos; });
}

void wallNormals(NativeMesh& mesh, const FloorBuild& floor) {
    const std::vector<CurvedFace> faces = curvedFaces(floor);
    if (faces.empty() || mesh.indices.size() < 3) {
        return;
    }
    const Topology topo = makeTopology(mesh);
    std::vector<char> curved(topo.tris.size(), 0);
    for (std::size_t k = 0; k < topo.tris.size(); ++k) {
        if (std::abs(topo.normals[k].z) > 0.5) {
            continue;
        }
        curved[k] = std::any_of(faces.begin(), faces.end(), [&](const CurvedFace& face) {
            return std::all_of(topo.tris[k].begin(), topo.tris[k].end(), [&](std::uint32_t p) { return liesOn(face, topo.points[p]); });
        }) ? 1 : 0;
    }
    groupNormals(mesh, topo, true, [&](std::uint32_t a, std::uint32_t b) {
        return (curved[a] || curved[b]) && topo.slots[a] == topo.slots[b] && dot(topo.normals[a], topo.normals[b]) > kCurveCos;
    });
}

}

namespace {

constexpr int kNormalsOrder = 420;

class NormalsStep final : public NativeStep {
public:
    std::string_view id() const override { return "normals"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return kNormalsOrder; }

    Status run(NativeBuildContext& context) const override {
        const BuildPlan& plan = *context.input->plan;
        const bool weighted = context.input->project != nullptr && context.input->project->settings.look.weightedNormals;
        std::vector<std::size_t> todo;
        for (std::size_t i = 0; i < context.objects.size(); ++i) {
            // Without weighted normals the faces stay as the earlier steps made them, flat but for a round shell. Only
            // curved walls and the rounded fronts of thatch still need smoothing.
            const std::string& kind = context.objects[i].kind;
            const bool wanted = weighted || kind == "walls" || kind == "roof_thatch";
            if (wanted && !context.objects[i].mesh.indices.empty()) {
                todo.push_back(i);
            }
        }
        unsigned threads = context.input->threads != 0 ? context.input->threads : std::max(1u, std::thread::hardware_concurrency());
        threads = std::max(1u, std::min<unsigned>(threads, static_cast<unsigned>(std::max<std::size_t>(1, todo.size()))));
        std::atomic<std::size_t> next{0};
        auto work = [&]() {
            while (true) {
                const std::size_t k = next.fetch_add(1);
                if (k >= todo.size() || nativekit::stopped(context)) {
                    return;
                }
                NativeWorkObject& object = context.objects[todo[k]];
                if (weighted || object.kind != "walls") {
                    nativekit::weightedNormals(object.mesh);
                    continue;
                }
                const int f = nativekit::floorIndex(plan, object.floor);
                if (f >= 0) {
                    nativekit::wallNormals(object.mesh, plan.floors[static_cast<std::size_t>(f)]);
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
            return fail(ErrorCode::Cancelled, "The build was cancelled.");
        }
        return {};
    }
};

const NativeStepRegistrar kNormalsRegistrar(std::make_unique<NormalsStep>());

}

}

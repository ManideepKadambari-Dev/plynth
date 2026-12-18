#include "Normals.h"

#include "StepKit.h"
#include "Topology.h"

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

}

void weightedNormals(NativeMesh& mesh) {
    if (mesh.indices.size() < 3) {
        return;
    }
    const Topology topo = makeTopology(mesh);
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
        if (dot(topo.normals[t1], topo.normals[t2]) < kSharpCos) {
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
        for (int c2 = 0; c2 < 3; ++c2) {
            const std::uint32_t r = root(parent, static_cast<std::uint32_t>(k * 3 + c2));
            sum[r] = sum[r] + areaNormal;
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

namespace {

constexpr int kNormalsOrder = 420;

class NormalsStep final : public NativeStep {
public:
    std::string_view id() const override { return "normals"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return kNormalsOrder; }

    Status run(NativeBuildContext& context) const override {
        std::vector<std::size_t> todo;
        for (std::size_t i = 0; i < context.objects.size(); ++i) {
            if (!context.objects[i].mesh.indices.empty()) {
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
                nativekit::weightedNormals(context.objects[todo[k]].mesh);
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

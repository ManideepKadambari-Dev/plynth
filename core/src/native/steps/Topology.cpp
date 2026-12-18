#include "Topology.h"

#include <cmath>
#include <numeric>
#include <unordered_map>

namespace plynth::nativekit {

namespace {

struct KeyHash {
    std::size_t operator()(const std::array<long long, 3>& k) const {
        std::size_t h = std::hash<long long>()(k[0]);
        h = h * 1000003u ^ std::hash<long long>()(k[1]);
        h = h * 1000003u ^ std::hash<long long>()(k[2]);
        return h;
    }
};

struct EdgeHash {
    std::size_t operator()(const std::pair<std::uint32_t, std::uint32_t>& e) const {
        return (static_cast<std::size_t>(e.first) << 32) ^ e.second;
    }
};

std::uint32_t find(std::vector<std::uint32_t>& parent, std::uint32_t i) {
    while (parent[i] != i) {
        parent[i] = parent[parent[i]];
        i = parent[i];
    }
    return i;
}

}

Topology makeTopology(const NativeMesh& mesh, double tolerance) {
    Topology t;
    t.weld.resize(mesh.positions.size());
    std::unordered_map<std::array<long long, 3>, std::uint32_t, KeyHash> ids;
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const Float3& p = mesh.positions[i];
        const std::array<long long, 3> key{std::llround(static_cast<double>(p.x) / tolerance),
                                           std::llround(static_cast<double>(p.y) / tolerance),
                                           std::llround(static_cast<double>(p.z) / tolerance)};
        auto it = ids.find(key);
        if (it == ids.end()) {
            it = ids.emplace(key, static_cast<std::uint32_t>(t.points.size())).first;
            t.points.push_back(toVec(p));
        }
        t.weld[i] = it->second;
    }
    const std::size_t count = mesh.indices.size() / 3;
    t.tris.resize(count);
    t.normals.resize(count);
    t.slots = triangleSlots(mesh);
    t.slots.resize(count);
    for (std::size_t k = 0; k < count; ++k) {
        for (int c = 0; c < 3; ++c) {
            t.tris[k][c] = t.weld[mesh.indices[k * 3 + c]];
        }
        t.normals[k] = triangleNormal(toVec(mesh.positions[mesh.indices[k * 3]]), toVec(mesh.positions[mesh.indices[k * 3 + 1]]),
                                      toVec(mesh.positions[mesh.indices[k * 3 + 2]]));
    }
    return t;
}

UvPlane uvPlaneOf(Vec3 a, Vec3 b, Vec3 c, Float2 ua, Float2 ub, Float2 uc) {
    UvPlane plane;
    const Vec3 e1 = b - a;
    const Vec3 e2 = c - a;
    const Vec3 n = cross(e1, e2);
    const double n2 = dot(n, n);
    if (n2 < 1e-24) {
        return plane;
    }
    const Vec3 r1 = cross(e2, n) * (1.0 / n2);
    const Vec3 r2 = cross(n, e1) * (1.0 / n2);
    plane.gradientU = r1 * (static_cast<double>(ub.x) - ua.x) + r2 * (static_cast<double>(uc.x) - ua.x);
    plane.gradientV = r1 * (static_cast<double>(ub.y) - ua.y) + r2 * (static_cast<double>(uc.y) - ua.y);
    plane.offsetU = ua.x - dot(plane.gradientU, a);
    plane.offsetV = ua.y - dot(plane.gradientV, a);
    plane.valid = true;
    return plane;
}

bool sameUvPlane(const UvPlane& a, const UvPlane& b, double tolerance) {
    if (!a.valid || !b.valid) {
        return false;
    }
    return length(a.gradientU - b.gradientU) < tolerance && length(a.gradientV - b.gradientV) < tolerance &&
           std::abs(a.offsetU - b.offsetU) < tolerance * 100.0 && std::abs(a.offsetV - b.offsetV) < tolerance * 100.0;
}

std::vector<std::uint32_t> planarRegions(const Topology& topology, const NativeMesh* uvSource, double cosLimit) {
    const std::size_t count = topology.tris.size();
    std::vector<std::uint32_t> parent(count);
    std::iota(parent.begin(), parent.end(), 0u);
    std::vector<UvPlane> planes;
    const bool useUv = uvSource != nullptr && !uvSource->uvs.empty() && uvSource->uvs[0].size() == uvSource->positions.size();
    if (useUv) {
        planes.resize(count);
        for (std::size_t k = 0; k < count; ++k) {
            const auto& m = *uvSource;
            planes[k] = uvPlaneOf(topology.points[topology.tris[k][0]], topology.points[topology.tris[k][1]],
                                  topology.points[topology.tris[k][2]], m.uvs[0][m.indices[k * 3]],
                                  m.uvs[0][m.indices[k * 3 + 1]], m.uvs[0][m.indices[k * 3 + 2]]);
        }
    }
    std::unordered_map<std::pair<std::uint32_t, std::uint32_t>, std::vector<std::uint32_t>, EdgeHash> edges;
    for (std::size_t k = 0; k < count; ++k) {
        for (int c = 0; c < 3; ++c) {
            const std::uint32_t a = topology.tris[k][c];
            const std::uint32_t b = topology.tris[k][(c + 1) % 3];
            if (a != b) {
                edges[{std::min(a, b), std::max(a, b)}].push_back(static_cast<std::uint32_t>(k));
            }
        }
    }
    for (const auto& [edge, list] : edges) {
        if (list.size() != 2) {
            continue;
        }
        const std::uint32_t a = list[0];
        const std::uint32_t b = list[1];
        if (topology.slots[a] != topology.slots[b] || dot(topology.normals[a], topology.normals[b]) < cosLimit) {
            continue;
        }
        if (useUv && !sameUvPlane(planes[a], planes[b])) {
            continue;
        }
        parent[find(parent, a)] = find(parent, b);
    }
    std::vector<std::uint32_t> region(count);
    std::unordered_map<std::uint32_t, std::uint32_t> numbers;
    for (std::size_t k = 0; k < count; ++k) {
        const std::uint32_t root = find(parent, static_cast<std::uint32_t>(k));
        auto it = numbers.find(root);
        if (it == numbers.end()) {
            it = numbers.emplace(root, static_cast<std::uint32_t>(numbers.size())).first;
        }
        region[k] = it->second;
    }
    return region;
}

}

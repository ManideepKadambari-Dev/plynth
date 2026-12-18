#include "UvFix.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace plynth::nativeuv {

namespace {

constexpr double kEmptyUvArea = 1e-10;
constexpr double kMinFaceArea = 1e-8;

double triangleArea(const NativeMesh& m, std::uint32_t a, std::uint32_t b, std::uint32_t c, double normal[3])
{
    const Float3& pa = m.positions[a];
    const Float3& pb = m.positions[b];
    const Float3& pc = m.positions[c];
    const double e1[3] = {double(pb.x) - pa.x, double(pb.y) - pa.y, double(pb.z) - pa.z};
    const double e2[3] = {double(pc.x) - pa.x, double(pc.y) - pa.y, double(pc.z) - pa.z};
    normal[0] = e1[1] * e2[2] - e1[2] * e2[1];
    normal[1] = e1[2] * e2[0] - e1[0] * e2[2];
    normal[2] = e1[0] * e2[1] - e1[1] * e2[0];
    return 0.5 * std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
}

double uvArea(const std::vector<Float2>& uv, std::uint32_t a, std::uint32_t b, std::uint32_t c)
{
    const double u1 = double(uv[b].x) - uv[a].x, v1 = double(uv[b].y) - uv[a].y;
    const double u2 = double(uv[c].x) - uv[a].x, v2 = double(uv[c].y) - uv[a].y;
    return 0.5 * std::abs(u1 * v2 - v1 * u2);
}

// 0: the XY plane, 1: the YZ plane, 2: the XZ plane, by the larger of the normal's components, as fix_uvs.py picks.
int planeOf(const double n[3])
{
    const double x = std::abs(n[0]), y = std::abs(n[1]), z = std::abs(n[2]);
    if (z >= x && z >= y) return 0;
    if (x >= y) return 1;
    return 2;
}

Float2 project(const Float3& p, int plane)
{
    switch (plane) {
    case 0: return {p.x, p.y};
    case 1: return {p.y, p.z};
    default: return {p.x, p.z};
    }
}

}

long long fixMeshUvs(NativeMesh& mesh)
{
    const std::size_t triangles = mesh.indices.size() / 3;
    if (triangles == 0 || mesh.positions.empty()) return 0;
    const bool needsMap = mesh.uvs.empty() || mesh.uvs[0].size() != mesh.positions.size();

    // For each triangle to change: where its UVs come from. kind >= 0 is a UV set to borrow, kind < 0 is -1 - plane.
    std::vector<int> kind(triangles, 0);
    std::vector<char> change(triangles, 0);
    long long changed = 0;
    for (std::size_t t = 0; t < triangles; ++t) {
        const std::uint32_t a = mesh.indices[t * 3], b = mesh.indices[t * 3 + 1], c = mesh.indices[t * 3 + 2];
        double n[3];
        const double area = triangleArea(mesh, a, b, c, n);
        if (!needsMap && !(uvArea(mesh.uvs[0], a, b, c) < kEmptyUvArea && area > kMinFaceArea)) continue;
        int from = -1 - planeOf(n);
        if (!needsMap) {
            for (std::size_t k = 2; k < mesh.uvs.size(); ++k) {
                if (mesh.uvs[k].size() == mesh.positions.size() && uvArea(mesh.uvs[k], a, b, c) >= kEmptyUvArea) {
                    from = static_cast<int>(k);
                    break;
                }
            }
        }
        kind[t] = from;
        change[t] = 1;
        ++changed;
    }
    if (changed == 0) return 0;

    if (needsMap) {
        if (mesh.uvs.empty()) mesh.uvs.emplace_back();
        mesh.uvs[0].assign(mesh.positions.size(), Float2{});
    }
    const std::size_t original = mesh.positions.size();
    std::map<std::pair<std::uint32_t, int>, std::uint32_t> made;
    std::vector<bool> used(original, false);
    for (std::size_t t = 0; t < triangles; ++t) {
        if (!change[t]) continue;
        for (std::size_t k = 0; k < 3; ++k) {
            std::uint32_t& index = mesh.indices[t * 3 + k];
            const std::uint32_t v = index;
            if (v >= original) continue;
            const auto key = std::make_pair(v, kind[t]);
            const auto found = made.find(key);
            if (found != made.end()) {
                index = found->second;
                continue;
            }
            std::uint32_t target = v;
            // With no map every vertex keeps its slot for the first plane it is used in; otherwise a copy is made.
            if (!needsMap || used[v]) {
                const std::size_t before = mesh.positions.size();
                target = static_cast<std::uint32_t>(before);
                mesh.positions.push_back(mesh.positions[v]);
                if (mesh.normals.size() == before) mesh.normals.push_back(mesh.normals[v]);
                if (mesh.tangents.size() == before) mesh.tangents.push_back(mesh.tangents[v]);
                for (std::vector<Float2>& set : mesh.uvs) {
                    if (set.size() == before) set.push_back(set[v]);
                }
            }
            used[v] = true;
            const int from = kind[t];
            mesh.uvs[0][target] = from >= 0 ? mesh.uvs[static_cast<std::size_t>(from)][v] : project(mesh.positions[v], -1 - from);
            made[key] = target;
            index = target;
        }
    }
    mesh.lods.clear();
    return changed;
}

}

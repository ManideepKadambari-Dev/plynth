#include "NativeWeld.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <numeric>
#include <type_traits>
#include <unordered_map>

namespace plynth::nativeweld {

namespace {

using PosKey = std::array<long long, 3>;

struct PosKeyHash {
    std::size_t operator()(const PosKey& k) const
    {
        std::size_t h = 1469598103934665603ull;
        for (const long long v : k) h = (h ^ static_cast<std::size_t>(v)) * 1099511628211ull;
        return h;
    }
};

PosKey keyOf(const Float3& p, double tolerance)
{
    return {std::llround(p.x / tolerance), std::llround(p.y / tolerance), std::llround(p.z / tolerance)};
}

// One id for every distinct place of the mesh.
std::vector<int> placeIds(const NativeMesh& mesh, double tolerance, int& count)
{
    std::unordered_map<PosKey, int, PosKeyHash> ids;
    std::vector<int> out(mesh.positions.size());
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const auto [it, added] = ids.try_emplace(keyOf(mesh.positions[i], tolerance), static_cast<int>(ids.size()));
        out[i] = it->second;
    }
    count = static_cast<int>(ids.size());
    return out;
}

float clean(float v) { return v == 0.0f ? 0.0f : v; }

}

// Merges vertices that agree on everything.
void weldVertices(NativeMesh& mesh)
{
    const std::size_t n = mesh.positions.size();
    if (n == 0) return;
    const std::size_t width = 3 + (mesh.normals.size() == n ? 3 : 0) + (mesh.tangents.size() == n ? 4 : 0) + 2 * mesh.uvs.size() +
                              (mesh.colours.size() == n ? 4 : 0) + (mesh.weathering.size() == n ? 4 : 0);
    std::vector<float> rows(n * width);
    for (std::size_t i = 0; i < n; ++i) {
        float* row = &rows[i * width];
        std::size_t k = 0;
        row[k++] = clean(mesh.positions[i].x);
        row[k++] = clean(mesh.positions[i].y);
        row[k++] = clean(mesh.positions[i].z);
        if (mesh.normals.size() == n) {
            row[k++] = clean(mesh.normals[i].x);
            row[k++] = clean(mesh.normals[i].y);
            row[k++] = clean(mesh.normals[i].z);
        }
        if (mesh.tangents.size() == n) {
            row[k++] = clean(mesh.tangents[i].x);
            row[k++] = clean(mesh.tangents[i].y);
            row[k++] = clean(mesh.tangents[i].z);
            row[k++] = clean(mesh.tangents[i].w);
        }
        for (const auto& set : mesh.uvs) {
            row[k++] = clean(set[i].x);
            row[k++] = clean(set[i].y);
        }
        for (const std::vector<Float4>* layer : {&mesh.colours, &mesh.weathering}) {
            if (layer->size() != n) continue;
            row[k++] = clean((*layer)[i].x);
            row[k++] = clean((*layer)[i].y);
            row[k++] = clean((*layer)[i].z);
            row[k++] = clean((*layer)[i].w);
        }
    }
    std::vector<std::uint32_t> order(n);
    std::iota(order.begin(), order.end(), 0u);
    const auto less = [&](std::uint32_t a, std::uint32_t b) {
        const float* ra = &rows[a * width];
        const float* rb = &rows[b * width];
        for (std::size_t k = 0; k < width; ++k) {
            if (ra[k] != rb[k]) return ra[k] < rb[k];
        }
        return a < b;
    };
    std::sort(order.begin(), order.end(), less);
    const auto same = [&](std::uint32_t a, std::uint32_t b) {
        return std::memcmp(&rows[a * width], &rows[b * width], width * sizeof(float)) == 0;
    };
    std::vector<std::uint32_t> representative(n);
    for (std::size_t i = 0; i < n;) {
        std::size_t j = i + 1;
        while (j < n && same(order[i], order[j])) ++j;
        for (std::size_t k = i; k < j; ++k) representative[order[k]] = order[i];
        i = j;
    }
    std::vector<std::uint32_t> renumber(n);
    std::uint32_t next = 0;
    for (std::uint32_t i = 0; i < n; ++i) {
        if (representative[i] == i) renumber[i] = next++;
    }
    for (std::uint32_t i = 0; i < n; ++i) renumber[i] = renumber[representative[i]];
    if (next == n) return;

    const auto compact = [&](auto& list) {
        if (list.size() != n) return;
        std::remove_reference_t<decltype(list)> out(next);
        for (std::uint32_t i = 0; i < n; ++i) {
            if (representative[i] == i) out[renumber[i]] = list[i];
        }
        list = std::move(out);
    };
    compact(mesh.positions);
    compact(mesh.normals);
    compact(mesh.tangents);
    compact(mesh.colours);
    compact(mesh.weathering);
    for (auto& set : mesh.uvs) compact(set);
    for (std::uint32_t& i : mesh.indices) i = renumber[i];
    for (NativeLod& lod : mesh.lods) {
        for (std::uint32_t& i : lod.indices) i = renumber[i];
    }
}

namespace {

struct OpenEdge {
    std::size_t triangle;
    int corner; // the edge runs from corner to corner + 1
};

struct EdgeKey {
    int a, b;
    bool operator<(const EdgeKey& o) const { return a != o.a ? a < o.a : b < o.b; }
};

}

// True when no edge is open.
bool isClosed(const NativeMesh& mesh, double tolerance)
{
    int count = 0;
    const std::vector<int> ids = placeIds(mesh, tolerance, count);
    std::map<EdgeKey, int> edges;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        for (int k = 0; k < 3; ++k) {
            const int a = ids[mesh.indices[i + static_cast<std::size_t>(k)]];
            const int b = ids[mesh.indices[i + static_cast<std::size_t>((k + 1) % 3)]];
            if (a == b) continue;
            ++edges[{std::min(a, b), std::max(a, b)}];
        }
    }
    return std::all_of(edges.begin(), edges.end(), [](const auto& e) { return e.second == 2; });
}

// Splits triangles at the vertices that lie on their open edges.
bool healTJunctions(NativeMesh& mesh, double tolerance)
{
    for (int pass = 0; pass < 24; ++pass) {
        int count = 0;
        const std::vector<int> ids = placeIds(mesh, tolerance, count);
        std::map<EdgeKey, std::vector<OpenEdge>> edges;
        for (std::size_t t = 0; t < mesh.indices.size() / 3; ++t) {
            for (int k = 0; k < 3; ++k) {
                const int a = ids[mesh.indices[t * 3 + static_cast<std::size_t>(k)]];
                const int b = ids[mesh.indices[t * 3 + static_cast<std::size_t>((k + 1) % 3)]];
                if (a == b) continue;
                edges[{std::min(a, b), std::max(a, b)}].push_back({t, k});
            }
        }
        std::vector<OpenEdge> open;
        std::vector<int> candidates;
        std::vector<bool> isCandidate(static_cast<std::size_t>(count), false);
        std::vector<Float3> placeOf(static_cast<std::size_t>(count));
        for (std::size_t v = 0; v < mesh.positions.size(); ++v) placeOf[static_cast<std::size_t>(ids[v])] = mesh.positions[v];
        for (const auto& [key, list] : edges) {
            if (list.size() != 1) continue;
            open.push_back(list.front());
            for (const int id : {key.a, key.b}) {
                if (!isCandidate[static_cast<std::size_t>(id)]) {
                    isCandidate[static_cast<std::size_t>(id)] = true;
                    candidates.push_back(id);
                }
            }
        }
        if (open.empty()) return true;
        if (static_cast<double>(open.size()) * static_cast<double>(candidates.size()) > 8e7) return false;

        // For each open edge the candidates that lie on it, by distance along it.
        struct Split {
            double t;
            int place;
        };
        std::map<std::pair<std::size_t, int>, std::vector<Split>> splits;
        std::vector<bool> touched(mesh.indices.size() / 3, false);
        for (const OpenEdge& e : open) {
            if (touched[e.triangle]) continue;
            const std::uint32_t ia = mesh.indices[e.triangle * 3 + static_cast<std::size_t>(e.corner)];
            const std::uint32_t ib = mesh.indices[e.triangle * 3 + static_cast<std::size_t>((e.corner + 1) % 3)];
            const Float3 a = mesh.positions[ia];
            const Float3 b = mesh.positions[ib];
            const double dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
            const double len2 = dx * dx + dy * dy + dz * dz;
            if (len2 < 1e-18) continue;
            std::vector<Split> found;
            for (const int c : candidates) {
                if (c == ids[ia] || c == ids[ib]) continue;
                const Float3 p = placeOf[static_cast<std::size_t>(c)];
                const double t = ((p.x - a.x) * dx + (p.y - a.y) * dy + (p.z - a.z) * dz) / len2;
                if (t <= 1e-6 || t >= 1.0 - 1e-6) continue;
                const double ex = a.x + dx * t - p.x, ey = a.y + dy * t - p.y, ez = a.z + dz * t - p.z;
                if (std::sqrt(ex * ex + ey * ey + ez * ez) <= tolerance) found.push_back({t, c});
            }
            if (found.empty()) continue;
            std::sort(found.begin(), found.end(), [](const Split& x, const Split& y) { return x.t < y.t; });
            splits[{e.triangle, e.corner}] = std::move(found);
            touched[e.triangle] = true;
        }
        if (splits.empty()) return false;

        // Rebuild every submesh's indices with the split triangles.
        std::vector<std::uint32_t> indices;
        std::vector<NativeSubmesh> submeshes = mesh.submeshes;
        const auto addVertex = [&](std::uint32_t ia, std::uint32_t ib, double t, int place) -> std::uint32_t {
            const auto lerp = [&](const Float3& x, const Float3& y) {
                return Float3{static_cast<float>(x.x + (y.x - x.x) * t), static_cast<float>(x.y + (y.y - x.y) * t),
                              static_cast<float>(x.z + (y.z - x.z) * t)};
            };
            mesh.positions.push_back(placeOf[static_cast<std::size_t>(place)]);
            if (mesh.normals.size() > std::max(ia, ib)) {
                Float3 n = lerp(mesh.normals[ia], mesh.normals[ib]);
                const float size = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
                if (size > 1e-12f) n = {n.x / size, n.y / size, n.z / size};
                mesh.normals.push_back(n);
            }
            if (mesh.tangents.size() > std::max(ia, ib)) {
                const Float4 x = mesh.tangents[ia];
                const Float4 y = mesh.tangents[ib];
                mesh.tangents.push_back({static_cast<float>(x.x + (y.x - x.x) * t), static_cast<float>(x.y + (y.y - x.y) * t),
                                         static_cast<float>(x.z + (y.z - x.z) * t), x.w});
            }
            for (auto& set : mesh.uvs) {
                if (set.size() <= std::max(ia, ib)) continue;
                const Float2 x = set[ia];
                const Float2 y = set[ib];
                set.push_back({static_cast<float>(x.x + (y.x - x.x) * t), static_cast<float>(x.y + (y.y - x.y) * t)});
            }
            return static_cast<std::uint32_t>(mesh.positions.size() - 1);
        };
        const std::vector<NativeSubmesh> oldSubmeshes = mesh.submeshes;
        const std::vector<std::uint32_t> oldIndices = mesh.indices;
        for (std::size_t s = 0; s < oldSubmeshes.size(); ++s) {
            const std::uint32_t first = static_cast<std::uint32_t>(indices.size());
            for (std::size_t i = oldSubmeshes[s].firstIndex; i < oldSubmeshes[s].firstIndex + oldSubmeshes[s].indexCount; i += 3) {
                const std::size_t t = i / 3;
                int corner = -1;
                const std::vector<Split>* list = nullptr;
                for (int k = 0; k < 3; ++k) {
                    if (const auto it = splits.find({t, k}); it != splits.end()) {
                        corner = k;
                        list = &it->second;
                    }
                }
                const std::uint32_t v[3] = {oldIndices[i], oldIndices[i + 1], oldIndices[i + 2]};
                if (!list) {
                    indices.insert(indices.end(), {v[0], v[1], v[2]});
                    continue;
                }
                const std::uint32_t a = v[corner];
                const std::uint32_t b = v[(corner + 1) % 3];
                const std::uint32_t c = v[(corner + 2) % 3];
                std::uint32_t previous = a;
                for (const Split& split : *list) {
                    const std::uint32_t p = addVertex(a, b, split.t, split.place);
                    indices.insert(indices.end(), {previous, p, c});
                    previous = p;
                }
                indices.insert(indices.end(), {previous, b, c});
            }
            submeshes[s].firstIndex = first;
            submeshes[s].indexCount = static_cast<std::uint32_t>(indices.size()) - first;
        }
        mesh.indices = std::move(indices);
        mesh.submeshes = std::move(submeshes);
    }
    return isClosed(mesh, tolerance);
}

// Averages normals over triangles that meet at one place and lie within an angle of each other.
void smoothNormals(NativeMesh& mesh, const std::function<bool(std::size_t)>& chosen, double angleRadians)
{
    int count = 0;
    const std::vector<int> ids = placeIds(mesh, 1e-5, count);
    const std::size_t triangles = mesh.indices.size() / 3;
    std::vector<std::array<double, 3>> face(triangles);
    std::vector<std::vector<std::size_t>> at(static_cast<std::size_t>(count));
    for (std::size_t t = 0; t < triangles; ++t) {
        const Float3 a = mesh.positions[mesh.indices[t * 3]];
        const Float3 b = mesh.positions[mesh.indices[t * 3 + 1]];
        const Float3 c = mesh.positions[mesh.indices[t * 3 + 2]];
        const double ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
        const double vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
        face[t] = {uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx};
        if (!chosen(t)) continue;
        for (int k = 0; k < 3; ++k) at[static_cast<std::size_t>(ids[mesh.indices[t * 3 + static_cast<std::size_t>(k)]])].push_back(t);
    }
    const double limit = std::cos(angleRadians);
    const auto unit = [](std::array<double, 3> v) {
        const double s = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        return s > 1e-18 ? std::array<double, 3>{v[0] / s, v[1] / s, v[2] / s} : std::array<double, 3>{0, 0, 1};
    };
    // New vertices for the corners, so a corner keeps its own average.
    std::vector<Float3> normals(mesh.positions.size());
    std::vector<bool> done(mesh.positions.size(), false);
    std::vector<std::uint32_t> indices = mesh.indices;
    for (std::size_t t = 0; t < triangles; ++t) {
        if (!chosen(t)) continue;
        const std::array<double, 3> own = unit(face[t]);
        for (int k = 0; k < 3; ++k) {
            const std::size_t corner = t * 3 + static_cast<std::size_t>(k);
            std::array<double, 3> sum{0, 0, 0};
            for (const std::size_t other : at[static_cast<std::size_t>(ids[mesh.indices[corner]])]) {
                const std::array<double, 3> u = unit(face[other]);
                if (own[0] * u[0] + own[1] * u[1] + own[2] * u[2] < limit) continue;
                for (int m = 0; m < 3; ++m) sum[static_cast<std::size_t>(m)] += face[other][static_cast<std::size_t>(m)];
            }
            const std::array<double, 3> n = unit(sum);
            const std::uint32_t vertex = mesh.indices[corner];
            // A vertex shared by corners with different averages is copied for each.
            if (done[vertex]) {
                const Float3 existing = normals[vertex];
                if (std::fabs(existing.x - n[0]) > 1e-5 || std::fabs(existing.y - n[1]) > 1e-5 || std::fabs(existing.z - n[2]) > 1e-5) {
                    mesh.positions.push_back(mesh.positions[vertex]);
                    for (auto& set : mesh.uvs) set.push_back(set[vertex]);
                    if (mesh.tangents.size() > vertex) mesh.tangents.push_back(mesh.tangents[vertex]);
                    normals.push_back({static_cast<float>(n[0]), static_cast<float>(n[1]), static_cast<float>(n[2])});
                    done.push_back(true);
                    indices[corner] = static_cast<std::uint32_t>(mesh.positions.size() - 1);
                }
            } else {
                normals[vertex] = {static_cast<float>(n[0]), static_cast<float>(n[1]), static_cast<float>(n[2])};
                done[vertex] = true;
            }
        }
    }
    mesh.indices = std::move(indices);
    for (std::size_t v = 0; v < normals.size(); ++v) {
        if (v < mesh.normals.size() && done[v]) mesh.normals[v] = normals[v];
        else if (v >= mesh.normals.size()) mesh.normals.push_back(normals[v]);
    }
}

}

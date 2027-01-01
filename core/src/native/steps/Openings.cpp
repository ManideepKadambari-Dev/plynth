#include "KitCut.h"
#include "StepKit.h"
#include "StepSupport.h"
#include "UvProject.h"

#include <manifold/manifold.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <tuple>
#include <unordered_map>

namespace plynth {

namespace {

using nativekit::Tri;
using manifold::Manifold;
using manifold::MeshGL64;

constexpr int kOpeningsOrder = 200;
constexpr int kCutTurns = 20;         // tries at one cut before the openings are cut one by one
constexpr double kMinimumShare = 0.5;
constexpr double kMaximumShare = 2.0;
constexpr double kWholeShare = 0.9;   // of an opening's volume: less, beside a wall that could not be cut, is a hole cut in part
constexpr double kMergeGap = 1e-4;    // metres
constexpr double kWeld = 1e-5;
constexpr std::string_view kBreakFallbackSlot = "Exterior_Wall";

// One corner of a wall triangle: its welded point and its UV (zero when the mesh has none).
struct WallTri {
    std::uint32_t v[3] = {0, 0, 0};
    Float2 uv[3];
    int run = 0;
};

// The wall mesh with its corners welded by position, so a cut sees one solid.
struct WallSoup {
    std::vector<Vec3> points;
    std::vector<WallTri> tris;
    std::vector<std::string> runSlots;
    bool hasUv = false;
};

using Key = std::tuple<long long, long long, long long>;

Key keyOf(const Float3& p) {
    return {std::llround(static_cast<double>(p.x) / kWeld), std::llround(static_cast<double>(p.y) / kWeld),
            std::llround(static_cast<double>(p.z) / kWeld)};
}

WallSoup weldWalls(const NativeMesh& mesh) {
    WallSoup soup;
    soup.hasUv = !mesh.uvs.empty() && mesh.uvs[0].size() == mesh.positions.size();
    std::map<Key, std::uint32_t> ids;
    std::vector<std::uint32_t> of(mesh.positions.size());
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const Key k = keyOf(mesh.positions[i]);
        auto it = ids.find(k);
        if (it == ids.end()) {
            it = ids.emplace(k, static_cast<std::uint32_t>(soup.points.size())).first;
            soup.points.push_back(nativekit::toVec(mesh.positions[i]));
        }
        of[i] = it->second;
    }
    for (const NativeSubmesh& sub : mesh.submeshes) {
        const int run = static_cast<int>(soup.runSlots.size());
        soup.runSlots.push_back(sub.slot);
        for (std::uint32_t k = sub.firstIndex; k + 2 < sub.firstIndex + sub.indexCount; k += 3) {
            WallTri t;
            t.run = run;
            for (int c = 0; c < 3; ++c) {
                const std::uint32_t index = mesh.indices[k + c];
                t.v[c] = of[index];
                if (soup.hasUv) {
                    t.uv[c] = mesh.uvs[0][index];
                }
            }
            if (t.v[0] == t.v[1] || t.v[1] == t.v[2] || t.v[0] == t.v[2]) {
                continue;
            }
            soup.tris.push_back(t);
        }
    }
    return soup;
}

// Splits triangles at the points that lie on one of their open edges, so an open crack closes. Returns whether any
// triangle changed.
bool healCracks(WallSoup& soup) {
    bool changed = false;
    for (int pass = 0; pass < 8; ++pass) {
        std::map<std::pair<std::uint32_t, std::uint32_t>, int> count;
        for (const WallTri& t : soup.tris) {
            for (int c = 0; c < 3; ++c) {
                const std::uint32_t a = t.v[c];
                const std::uint32_t b = t.v[(c + 1) % 3];
                ++count[{std::min(a, b), std::max(a, b)}];
            }
        }
        std::set<std::uint32_t> open;
        for (const auto& [edge, n] : count) {
            if (n == 1) {
                open.insert(edge.first);
                open.insert(edge.second);
            }
        }
        if (open.empty()) {
            break;
        }
        std::map<std::tuple<long long, long long, long long>, std::vector<std::uint32_t>> grid;
        constexpr double cell = 0.5;
        auto cellOf = [&](double v) { return static_cast<long long>(std::floor(v / cell)); };
        for (std::uint32_t v : open) {
            const Vec3& p = soup.points[v];
            grid[{cellOf(p.x), cellOf(p.y), cellOf(p.z)}].push_back(v);
        }
        bool any = false;
        std::vector<WallTri> next;
        next.reserve(soup.tris.size());
        for (const WallTri& t : soup.tris) {
            bool split = false;
            for (int c = 0; c < 3 && !split; ++c) {
                const std::uint32_t a = t.v[c];
                const std::uint32_t b = t.v[(c + 1) % 3];
                if (count[{std::min(a, b), std::max(a, b)}] != 1) {
                    continue;
                }
                const Vec3 pa = soup.points[a];
                const Vec3 pb = soup.points[b];
                const Vec3 ab = pb - pa;
                const double len2 = nativekit::dot(ab, ab);
                if (len2 < 1e-12) {
                    continue;
                }
                std::vector<std::pair<double, std::uint32_t>> found;
                for (long long x = cellOf(std::min(pa.x, pb.x) - 1e-4); x <= cellOf(std::max(pa.x, pb.x) + 1e-4); ++x) {
                    for (long long y = cellOf(std::min(pa.y, pb.y) - 1e-4); y <= cellOf(std::max(pa.y, pb.y) + 1e-4); ++y) {
                        for (long long z = cellOf(std::min(pa.z, pb.z) - 1e-4); z <= cellOf(std::max(pa.z, pb.z) + 1e-4);
                             ++z) {
                            const auto it = grid.find({x, y, z});
                            if (it == grid.end()) {
                                continue;
                            }
                            for (std::uint32_t v : it->second) {
                                if (v == a || v == b) {
                                    continue;
                                }
                                const Vec3 ap = soup.points[v] - pa;
                                const double s = nativekit::dot(ap, ab) / len2;
                                if (s <= 1e-6 || s >= 1.0 - 1e-6) {
                                    continue;
                                }
                                const Vec3 off = ap - ab * s;
                                if (nativekit::length(off) < 2e-5) {
                                    found.emplace_back(s, v);
                                }
                            }
                        }
                    }
                }
                if (found.empty()) {
                    continue;
                }
                std::sort(found.begin(), found.end());
                const std::uint32_t apex = t.v[(c + 2) % 3];
                const Float2 ua = t.uv[c];
                const Float2 ub = t.uv[(c + 1) % 3];
                const Float2 uc = t.uv[(c + 2) % 3];
                std::uint32_t last = a;
                Float2 lastUv = ua;
                for (const auto& [s, v] : found) {
                    WallTri n;
                    n.run = t.run;
                    const Float2 uv{static_cast<float>(ua.x + (ub.x - ua.x) * s), static_cast<float>(ua.y + (ub.y - ua.y) * s)};
                    n.v[0] = last;
                    n.v[1] = v;
                    n.v[2] = apex;
                    n.uv[0] = lastUv;
                    n.uv[1] = uv;
                    n.uv[2] = uc;
                    next.push_back(n);
                    last = v;
                    lastUv = uv;
                }
                WallTri n;
                n.run = t.run;
                n.v[0] = last;
                n.v[1] = b;
                n.v[2] = apex;
                n.uv[0] = lastUv;
                n.uv[1] = ub;
                n.uv[2] = uc;
                next.push_back(n);
                split = true;
                any = true;
            }
            if (!split) {
                next.push_back(t);
            }
        }
        soup.tris = std::move(next);
        if (!any) {
            break;
        }
        changed = true;
    }
    return changed;
}

// The input form of a wall soup: one run per slot, each with its own original id.
MeshGL64 wallGl(const WallSoup& soup, const std::vector<std::uint32_t>& runIds) {
    MeshGL64 gl;
    gl.numProp = soup.hasUv ? 5 : 3;
    std::map<std::tuple<std::uint32_t, float, float>, std::uint64_t> props;
    std::map<std::uint32_t, std::uint64_t> firstOf;
    std::vector<std::uint32_t> order;
    for (std::size_t r = 0; r < soup.runSlots.size(); ++r) {
        gl.runIndex.push_back(gl.triVerts.size());
        gl.runOriginalID.push_back(runIds[r]);
        for (const WallTri& t : soup.tris) {
            if (t.run != static_cast<int>(r)) {
                continue;
            }
            for (int c = 0; c < 3; ++c) {
                const float u = soup.hasUv ? t.uv[c].x : 0.0f;
                const float v = soup.hasUv ? t.uv[c].y : 0.0f;
                const auto key = std::make_tuple(t.v[c], u, v);
                auto it = props.find(key);
                if (it == props.end()) {
                    const std::uint64_t index = gl.vertProperties.size() / gl.numProp;
                    const Vec3& p = soup.points[t.v[c]];
                    gl.vertProperties.push_back(p.x);
                    gl.vertProperties.push_back(p.y);
                    gl.vertProperties.push_back(p.z);
                    if (soup.hasUv) {
                        gl.vertProperties.push_back(u);
                        gl.vertProperties.push_back(v);
                    }
                    it = props.emplace(key, index).first;
                    const auto first = firstOf.find(t.v[c]);
                    if (first == firstOf.end()) {
                        firstOf.emplace(t.v[c], index);
                    } else {
                        gl.mergeFromVert.push_back(index);
                        gl.mergeToVert.push_back(first->second);
                    }
                }
                gl.triVerts.push_back(it->second);
            }
        }
    }
    gl.runIndex.push_back(gl.triVerts.size());
    return gl;
}

// One opening's (or ruin break's) cutter.
struct Cutter {
    Id id;
    Id wall;
    std::string slot;
    double expected = 0.0;
    bool partial = false;
    bool mustReach = false;
    bool uncut = false;
    std::optional<Manifold> solid;
    std::uint32_t runId = 0;
    bool failed = false;
};

// Makes the closed cutter solid between two rings. flat is the outline in the cutter's own (u, v).
MeshGL64 cutterGl(const std::vector<Vec3>& right, const std::vector<Vec3>& left, const std::vector<Vec2>& flat,
                  Vec2 tangent, std::uint32_t runId) {
    MeshGL64 gl;
    gl.numProp = 3;
    const std::size_t n = right.size();
    for (const auto* ring : {&right, &left}) {
        for (const Vec3& p : *ring) {
            gl.vertProperties.push_back(p.x);
            gl.vertProperties.push_back(p.y);
            gl.vertProperties.push_back(p.z);
        }
    }
    Vec3 mid{};
    Vec3 across{};
    for (std::size_t i = 0; i < n; ++i) {
        mid = mid + (right[i] + left[i]) * (0.5 / static_cast<double>(n));
        across = across + (right[i] - left[i]);
    }
    across = nativekit::normalized(across);
    const std::vector<Tri> caps = nativekit::triangulate({flat});
    auto push = [&](std::uint64_t a, std::uint64_t b, std::uint64_t c) {
        gl.triVerts.push_back(a);
        gl.triVerts.push_back(b);
        gl.triVerts.push_back(c);
    };
    for (const Tri& t : caps) {
        const std::uint64_t a = t[0];
        const std::uint64_t b = t[1];
        const std::uint64_t c = t[2];
        const Vec3 nr = nativekit::cross(right[b] - right[a], right[c] - right[a]);
        if (nativekit::dot(nr, across) >= 0.0) {
            push(a, b, c);
            push(n + a, n + c, n + b);
        } else {
            push(a, c, b);
            push(n + a, n + b, n + c);
        }
    }
    const bool ccw = nativekit::ringArea(flat) > 0.0;
    const Vec3 uvec{tangent.x, tangent.y, 0.0};
    const Vec3 zvec{0.0, 0.0, 1.0};
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t j = (i + 1) % n;
        const Vec2 e{flat[j].x - flat[i].x, flat[j].y - flat[i].y};
        const Vec2 out = ccw ? Vec2{e.y, -e.x} : Vec2{-e.y, e.x};
        const Vec3 outward = uvec * out.x + zvec * out.y;
        const Vec3 normal = nativekit::cross(right[j] - right[i], left[j] - right[j]);
        if (nativekit::dot(normal, outward) >= 0.0) {
            push(i, j, n + j);
            push(i, n + j, n + i);
        } else {
            push(i, n + j, j);
            push(i, n + i, n + j);
        }
    }
    gl.runIndex = {0, gl.triVerts.size()};
    gl.runOriginalID = {runId};
    return gl;
}

std::vector<Vec2> flatOf(const std::vector<Vec3>& right, Vec2 centre, Vec2 tangent) {
    std::vector<Vec2> flat;
    flat.reserve(right.size());
    for (const Vec3& p : right) {
        flat.push_back({(p.x - centre.x) * tangent.x + (p.y - centre.y) * tangent.y, p.z});
    }
    return flat;
}

// The direction a ruin's break runs along its wall in world X and Y: the way its ring moves as the distance along the
// wall grows.
Vec2 breakTangent(const WallBreak& b) {
    Vec2 mid{};
    double along = 0.0;
    const double n = static_cast<double>(b.right.size());
    for (std::size_t i = 0; i < b.right.size(); ++i) {
        mid.x += (b.right[i].x + b.left[i].x) / (2.0 * n);
        mid.y += (b.right[i].y + b.left[i].y) / (2.0 * n);
        along += b.outline[i].x / n;
    }
    Vec2 sum{};
    for (std::size_t i = 0; i < b.right.size(); ++i) {
        const double step = b.outline[i].x - along;
        sum.x += step * ((b.right[i].x + b.left[i].x) / 2.0 - mid.x);
        sum.y += step * ((b.right[i].y + b.left[i].y) / 2.0 - mid.y);
    }
    const double size = std::hypot(sum.x, sum.y);
    return size > 0.0 ? Vec2{sum.x / size, sum.y / size} : Vec2{1.0, 0.0};
}

double polygonArea(const std::vector<Vec2>& points) { return std::abs(nativekit::ringArea(points)); }

// The cut wall as a native mesh: every triangle owns its corners. Faces of a cutter take their UVs from the world
// plane they face; the rest keep what they had.
NativeMesh meshFromResult(const MeshGL64& out, const std::unordered_map<std::uint32_t, std::string>& slotOf,
                          const std::set<std::uint32_t>& cutIds, bool hasUv, const std::string& name,
                          const std::string& fallbackSlot) {
    NativeMesh mesh;
    mesh.name = name;
    const std::size_t numProp = out.numProp;
    const std::size_t triangles = out.triVerts.size() / 3;
    std::vector<std::uint32_t> triRun(triangles, 0);
    for (std::size_t r = 0; r + 1 < out.runIndex.size(); ++r) {
        for (std::size_t k = out.runIndex[r] / 3; k < out.runIndex[r + 1] / 3 && k < triangles; ++k) {
            triRun[k] = out.runOriginalID[r];
        }
    }
    std::vector<std::string> order;
    std::vector<std::vector<std::size_t>> byRun;
    auto slotName = [&](std::uint32_t id) {
        const auto it = slotOf.find(id);
        return it == slotOf.end() ? fallbackSlot : it->second;
    };
    for (std::size_t t = 0; t < triangles; ++t) {
        const std::string s = slotName(triRun[t]);
        auto pos = std::find(order.begin(), order.end(), s);
        if (pos == order.end()) {
            order.push_back(s);
            byRun.emplace_back();
            pos = order.end() - 1;
        }
        byRun[static_cast<std::size_t>(pos - order.begin())].push_back(t);
    }
    if (hasUv) {
        mesh.uvs.emplace_back();
    }
    for (std::size_t r = 0; r < order.size(); ++r) {
        NativeSubmesh sub;
        sub.slot = order[r];
        sub.firstIndex = static_cast<std::uint32_t>(mesh.indices.size());
        for (std::size_t t : byRun[r]) {
            Vec3 p[3];
            Float2 uv[3];
            for (int c = 0; c < 3; ++c) {
                const std::size_t v = static_cast<std::size_t>(out.triVerts[t * 3 + c]);
                p[c] = {out.vertProperties[v * numProp], out.vertProperties[v * numProp + 1],
                        out.vertProperties[v * numProp + 2]};
                if (hasUv) {
                    uv[c] = {static_cast<float>(out.vertProperties[v * numProp + 3]),
                             static_cast<float>(out.vertProperties[v * numProp + 4])};
                }
            }
            const Vec3 n = nativekit::triangleNormal(p[0], p[1], p[2]);
            const bool cut = cutIds.count(triRun[t]) > 0;
            for (int c = 0; c < 3; ++c) {
                mesh.indices.push_back(static_cast<std::uint32_t>(mesh.positions.size()));
                mesh.positions.push_back(nativekit::toFloat(p[c]));
                mesh.normals.push_back(nativekit::toFloat(n));
                if (hasUv) {
                    mesh.uvs[0].push_back(cut ? nativekit::projectUv(p[c], n, std::nullopt) : uv[c]);
                }
            }
        }
        sub.indexCount = static_cast<std::uint32_t>(mesh.indices.size()) - sub.firstIndex;
        mesh.submeshes.push_back(std::move(sub));
    }
    nativekit::computeBounds(mesh);
    return mesh;
}

// What a cut of one floor's walls came to.
struct CutOutcome {
    bool ok = false;
    NativeMesh mesh;
};

// The separate solids of a wall soup. Triangles belong together when they share an edge nothing else uses, so two solids
// that only touch stay apart, and when open edges of theirs meet, so a cracked solid stays whole.
std::vector<WallSoup> separateSolids(const WallSoup& soup) {
    std::vector<std::uint32_t> parent(soup.tris.size());
    for (std::uint32_t i = 0; i < parent.size(); ++i) {
        parent[i] = i;
    }
    const auto rootOf = [&](std::uint32_t i) {
        while (parent[i] != i) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    };
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<std::uint32_t>> users;
    for (std::uint32_t t = 0; t < soup.tris.size(); ++t) {
        for (int c = 0; c < 3; ++c) {
            const std::uint32_t a = soup.tris[t].v[c];
            const std::uint32_t b = soup.tris[t].v[(c + 1) % 3];
            users[{std::min(a, b), std::max(a, b)}].push_back(t);
        }
    }
    std::map<std::uint32_t, std::uint32_t> openAt;
    for (const auto& [edge, list] : users) {
        if (list.size() == 2) {
            parent[rootOf(list[0])] = rootOf(list[1]);
        } else if (list.size() == 1) {
            for (const std::uint32_t v : {edge.first, edge.second}) {
                const auto [found, fresh] = openAt.emplace(v, list[0]);
                if (!fresh) {
                    parent[rootOf(list[0])] = rootOf(found->second);
                }
            }
        }
    }
    std::map<std::uint32_t, std::size_t> numberOf;
    std::vector<WallSoup> out;
    for (std::uint32_t t = 0; t < soup.tris.size(); ++t) {
        const auto [found, fresh] = numberOf.emplace(rootOf(t), out.size());
        if (fresh) {
            WallSoup piece;
            piece.points = soup.points;
            piece.runSlots = soup.runSlots;
            piece.hasUv = soup.hasUv;
            out.push_back(std::move(piece));
        }
        out[found->second].tris.push_back(soup.tris[t]);
    }
    return out;
}

// A wall piece as a closed solid: as it is, then with its cracks healed, then with its open edges merged where they lie
// closer than kMergeGap. Empty when it stays open.
std::optional<Manifold> closedSolid(WallSoup& piece, const std::vector<std::uint32_t>& runIds) {
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (attempt == 1 && !healCracks(piece)) {
            continue;
        }
        MeshGL64 gl = wallGl(piece, runIds);
        if (attempt == 2) {
            gl.tolerance = kMergeGap;
            gl.Merge();
        }
        Manifold solid(gl);
        if (solid.Status() == Manifold::Error::NoError && !solid.IsEmpty() && solid.Volume() > 0.0) {
            return solid;
        }
    }
    return std::nullopt;
}

// Whether a face of a wall piece reaches into a box.
bool reachesInto(const WallSoup& piece, const manifold::Box& box) {
    constexpr double overlap = 1e-6;
    const double low[3] = {box.min.x, box.min.y, box.min.z};
    const double high[3] = {box.max.x, box.max.y, box.max.z};
    for (const WallTri& t : piece.tris) {
        const Vec3 p[3] = {piece.points[t.v[0]], piece.points[t.v[1]], piece.points[t.v[2]]};
        const double lo[3] = {std::min({p[0].x, p[1].x, p[2].x}), std::min({p[0].y, p[1].y, p[2].y}), std::min({p[0].z, p[1].z, p[2].z})};
        const double hi[3] = {std::max({p[0].x, p[1].x, p[2].x}), std::max({p[0].y, p[1].y, p[2].y}), std::max({p[0].z, p[1].z, p[2].z})};
        bool inside = true;
        for (int k = 0; k < 3; ++k) {
            inside = inside && lo[k] < high[k] - overlap && hi[k] > low[k] + overlap;
        }
        if (inside) {
            return true;
        }
    }
    return false;
}

// The triangles of a wall piece as a mesh, every triangle with corners of its own.
NativeMesh meshFromSoup(const WallSoup& piece) {
    NativeMesh mesh;
    if (piece.hasUv) {
        mesh.uvs.emplace_back();
    }
    for (std::size_t r = 0; r < piece.runSlots.size(); ++r) {
        NativeSubmesh sub;
        sub.slot = piece.runSlots[r];
        sub.firstIndex = static_cast<std::uint32_t>(mesh.indices.size());
        for (const WallTri& t : piece.tris) {
            if (t.run != static_cast<int>(r)) {
                continue;
            }
            const Vec3 n = nativekit::triangleNormal(piece.points[t.v[0]], piece.points[t.v[1]], piece.points[t.v[2]]);
            for (int c = 0; c < 3; ++c) {
                mesh.indices.push_back(static_cast<std::uint32_t>(mesh.positions.size()));
                mesh.positions.push_back(nativekit::toFloat(piece.points[t.v[c]]));
                mesh.normals.push_back(nativekit::toFloat(n));
                if (piece.hasUv) {
                    mesh.uvs[0].push_back(t.uv[c]);
                }
            }
        }
        sub.indexCount = static_cast<std::uint32_t>(mesh.indices.size()) - sub.firstIndex;
        if (sub.indexCount > 0) {
            mesh.submeshes.push_back(std::move(sub));
        }
    }
    return mesh;
}

// Meshes whose triangles have corners of their own as one mesh, one run for each slot.
NativeMesh joinedMeshes(const std::vector<NativeMesh>& meshes, const std::string& name, bool hasUv) {
    std::vector<std::string> slots;
    for (const NativeMesh& m : meshes) {
        for (const NativeSubmesh& s : m.submeshes) {
            if (std::find(slots.begin(), slots.end(), s.slot) == slots.end()) {
                slots.push_back(s.slot);
            }
        }
    }
    NativeMesh out;
    out.name = name;
    if (hasUv) {
        out.uvs.emplace_back();
    }
    for (const std::string& slot : slots) {
        NativeSubmesh sub;
        sub.slot = slot;
        sub.firstIndex = static_cast<std::uint32_t>(out.indices.size());
        for (const NativeMesh& m : meshes) {
            for (const NativeSubmesh& s : m.submeshes) {
                if (s.slot != slot) {
                    continue;
                }
                for (std::uint32_t k = s.firstIndex; k < s.firstIndex + s.indexCount; ++k) {
                    const std::uint32_t from = m.indices[k];
                    out.indices.push_back(static_cast<std::uint32_t>(out.positions.size()));
                    out.positions.push_back(m.positions[from]);
                    out.normals.push_back(m.normals[from]);
                    if (hasUv) {
                        out.uvs[0].push_back(m.uvs[0][from]);
                    }
                }
            }
        }
        sub.indexCount = static_cast<std::uint32_t>(out.indices.size()) - sub.firstIndex;
        out.submeshes.push_back(std::move(sub));
    }
    nativekit::computeBounds(out);
    return out;
}

// Cuts walls that are not one clean solid: every separate solid is cut on its own. One that stays open is kept uncut, and
// only the cutters that need it fail.
CutOutcome cutApart(const WallSoup& soup, const std::vector<std::uint32_t>& runIds,
                    std::unordered_map<std::uint32_t, std::string> slotOf, std::vector<Cutter>& cutters, const std::string& name) {
    CutOutcome outcome;
    std::vector<Manifold> solids;
    std::vector<WallSoup> open;
    for (WallSoup& piece : separateSolids(soup)) {
        if (std::optional<Manifold> solid = closedSolid(piece, runIds)) {
            solids.push_back(std::move(*solid));
        } else {
            open.push_back(std::move(piece));
        }
    }
    if (solids.empty()) {
        return outcome;
    }
    std::set<std::uint32_t> cutIds;
    for (Cutter& c : cutters) {
        if (!c.solid || c.solid->Status() != Manifold::Error::NoError || c.solid->IsEmpty()) {
            c.failed = true;
            continue;
        }
        const manifold::Box box = c.solid->BoundingBox();
        double removed = 0.0;
        for (const Manifold& solid : solids) {
            if (solid.BoundingBox().DoesOverlap(box)) {
                removed += solid.Boolean(*c.solid, manifold::OpType::Intersect).Volume();
            }
        }
        const bool reached = removed > 1e-9;
        const double least = c.partial ? 0.0 : c.expected * kMinimumShare;
        const double whole = c.partial ? 1e-9 : c.expected * kWholeShare;
        const bool spoilt = removed < whole && std::any_of(open.begin(), open.end(), [&](const WallSoup& p) { return reachesInto(p, box); });
        if ((c.mustReach && !reached) || removed < least || removed > c.expected * kMaximumShare || spoilt) {
            c.failed = true;
            continue;
        }
        slotOf[c.runId] = c.slot;
        cutIds.insert(c.runId);
    }
    const std::string fallback = soup.runSlots.empty() ? std::string() : soup.runSlots[0];
    std::vector<NativeMesh> meshes;
    for (Manifold& solid : solids) {
        for (Cutter& c : cutters) {
            if (c.failed || !solid.BoundingBox().DoesOverlap(c.solid->BoundingBox())) {
                continue;
            }
            const Manifold step = solid.Boolean(*c.solid, manifold::OpType::Subtract);
            if (step.Status() == Manifold::Error::NoError) {
                solid = step;
            } else {
                c.failed = true;
            }
        }
        if (!solid.IsEmpty()) {
            meshes.push_back(meshFromResult(solid.GetMeshGL64(), slotOf, cutIds, soup.hasUv, name, fallback));
        }
    }
    for (const WallSoup& piece : open) {
        meshes.push_back(meshFromSoup(piece));
    }
    outcome.mesh = joinedMeshes(meshes, name, soup.hasUv);
    outcome.ok = true;
    return outcome;
}

// Says whether every face of a cut wall still names the wall slot or the cutter it came from.
bool knowsFaces(const MeshGL64& mesh, const std::unordered_map<std::uint32_t, std::string>& slotOf) {
    return std::all_of(mesh.runOriginalID.begin(), mesh.runOriginalID.end(), [&](std::uint32_t id) { return slotOf.count(id) != 0; });
}

CutOutcome cutWalls(const NativeMesh& walls, std::vector<Cutter>& cutters, NativeBuildContext& context,
                    const Id& floor, const std::string& breakSlot) {
    CutOutcome outcome;
    WallSoup soup = weldWalls(walls);
    if (soup.tris.empty()) {
        return outcome;
    }
    const std::uint32_t first = Manifold::ReserveIDs(static_cast<std::uint32_t>(soup.runSlots.size()));
    std::vector<std::uint32_t> runIds;
    std::unordered_map<std::uint32_t, std::string> slotOf;
    for (std::size_t r = 0; r < soup.runSlots.size(); ++r) {
        runIds.push_back(first + static_cast<std::uint32_t>(r));
        slotOf[runIds.back()] = soup.runSlots[r];
    }
    Manifold wall(wallGl(soup, runIds));
    if (wall.Status() != Manifold::Error::NoError) {
        if (!healCracks(soup)) {
            return cutApart(soup, runIds, slotOf, cutters, walls.name);
        }
        wall = Manifold(wallGl(soup, runIds));
        if (wall.Status() != Manifold::Error::NoError) {
            return cutApart(soup, runIds, slotOf, cutters, walls.name);
        }
    }
    (void)breakSlot;
    std::set<std::uint32_t> cutIds;
    std::vector<Manifold> good;
    const double before = wall.Volume();
    for (Cutter& c : cutters) {
        if (!c.solid || c.solid->Status() != Manifold::Error::NoError || c.solid->IsEmpty()) {
            c.failed = true;
            continue;
        }
        const double removed = wall.Boolean(*c.solid, manifold::OpType::Intersect).Volume();
        const double least = c.partial ? 0.0 : c.expected * kMinimumShare;
        const bool reached = removed > 1e-9;
        if ((c.mustReach && !reached) || removed < least || removed > c.expected * kMaximumShare) {
            c.failed = true;
            continue;
        }
        slotOf[c.runId] = c.slot;
        cutIds.insert(c.runId);
        good.push_back(*c.solid);
    }
    (void)before;
    Manifold result = wall;
    bool whole = good.empty();
    // The library can lose which cutter a face came from while another thread cuts too, so such a result is made again.
    for (int turn = 0; turn < kCutTurns && !whole; ++turn) {
        result = wall.Boolean(Manifold::BatchBoolean(good, manifold::OpType::Add), manifold::OpType::Subtract);
        if (result.Status() != Manifold::Error::NoError) {
            break;
        }
        whole = knowsFaces(result.GetMeshGL64(), slotOf);
    }
    if (!whole) {
        result = wall;
        for (Cutter& c : cutters) {
            if (c.failed) {
                continue;
            }
            Manifold step = result.Boolean(*c.solid, manifold::OpType::Subtract);
            if (step.Status() == Manifold::Error::NoError) {
                result = step;
            } else {
                c.failed = true;
            }
        }
    }
    (void)context;
    (void)floor;
    outcome.ok = true;
    const MeshGL64 out = result.GetMeshGL64();
    outcome.mesh = meshFromResult(out, slotOf, cutIds, soup.hasUv, walls.name, soup.runSlots.empty() ? "" : soup.runSlots[0]);
    return outcome;
}

class OpeningsStep final : public NativeStep {
public:
    std::string_view id() const override { return "openings"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return kOpeningsOrder; }

    Status run(NativeBuildContext& context) const override {
        const BuildPlan& plan = *context.input->plan;
        for (std::size_t f = 0; f < plan.floors.size(); ++f) {
            if (nativekit::stopped(context)) {
                return fail(ErrorCode::Cancelled, "The build was cancelled.");
            }
            cutFloor(context, plan, f);
        }
        return {};
    }

private:
    static std::string revealSlot(const BuildPlan& plan, std::size_t f, const Id& opening) {
        if (f < plan.floorMaterials.size()) {
            for (const OpeningMaterialIds& m : plan.floorMaterials[f].openings) {
                if (m.opening == opening && !m.revealSlot.empty()) {
                    return m.revealSlot;
                }
            }
        }
        return std::string(kBreakFallbackSlot);
    }

    static std::string thresholdSlot(const BuildPlan& plan, std::size_t f, const Id& opening) {
        if (f < plan.floorMaterials.size()) {
            for (const OpeningMaterialIds& m : plan.floorMaterials[f].openings) {
                if (m.opening == opening && !m.thresholdSlot.empty()) {
                    return m.thresholdSlot;
                }
            }
        }
        return "Threshold";
    }

    void cutFloor(NativeBuildContext& context, const BuildPlan& plan, std::size_t f) const {
        const FloorBuild& floor = plan.floors[f];
        NativeWorkObject* walls = nativekit::findObject(context, "walls", floor.id);
        std::vector<Cutter> cutters;
        std::vector<const OpeningBuild*> thresholdOpenings;
        const std::uint32_t total = static_cast<std::uint32_t>(floor.openings.size()) +
                                    (f < plan.wallBreaks.size() ? static_cast<std::uint32_t>(plan.wallBreaks[f].size()) : 0u);
        const std::uint32_t firstId = total > 0 ? Manifold::ReserveIDs(total) : 0u;
        std::uint32_t next = firstId;
        for (const OpeningBuild& o : floor.openings) {
            if (o.uncut) {
                if (!o.threshold.empty()) {
                    thresholdOpenings.push_back(&o);
                }
                ++next;
                continue;
            }
            Cutter c;
            c.id = o.id;
            c.wall = o.wall;
            c.slot = revealSlot(plan, f, o.id);
            c.runId = next++;
            c.expected = polygonArea(o.outline) * o.thickness;
            if (walls != nullptr && o.cutter.right.size() >= 3 && o.cutter.right.size() == o.cutter.left.size()) {
                const std::vector<Vec2> flat = flatOf(o.cutter.right, o.centre, o.tangent);
                c.solid = Manifold(cutterGl(o.cutter.right, o.cutter.left, flat, o.tangent, c.runId));
            }
            cutters.push_back(std::move(c));
        }
        const std::size_t openingCutters = cutters.size();
        if (f < plan.wallBreaks.size()) {
            for (const WallBreak& b : plan.wallBreaks[f]) {
                Cutter c;
                c.id = b.wall;
                c.wall = b.wall;
                c.slot = breakSlot(plan, f, b.wall);
                c.partial = true;
                c.mustReach = true;
                c.runId = next++;
                c.expected = polygonArea(b.outline) * b.thickness;
                if (walls != nullptr && b.right.size() >= 3 && b.right.size() == b.left.size() && b.right.size() == b.outline.size()) {
                    c.solid = Manifold(cutterGl(b.right, b.left, b.outline, breakTangent(b), c.runId));
                }
                cutters.push_back(std::move(c));
            }
        }
        if (walls == nullptr) {
            for (std::size_t i = 0; i < openingCutters; ++i) {
                nativekit::report(context, "openings", "cut_failed", BuildSeverity::Error,
                                  "There are no walls to cut the opening into.", floor.id, cutters[i].id);
            }
        } else if (!cutters.empty()) {
            CutOutcome outcome = cutWalls(walls->mesh, cutters, context, floor.id, {});
            if (outcome.ok) {
                walls->mesh = std::move(outcome.mesh);
            } else {
                for (Cutter& c : cutters) {
                    c.failed = true;
                }
            }
            for (const Cutter& c : cutters) {
                if (c.failed) {
                    const bool isBreak = &c - cutters.data() >= static_cast<std::ptrdiff_t>(openingCutters);
                    nativekit::report(context, "openings", "cut_failed", BuildSeverity::Error,
                                      isBreak ? "The ruin's break could not be cut into its wall."
                                              : "The opening could not be cut into its wall.",
                                      floor.id, c.id);
                } else if (&c - cutters.data() < static_cast<std::ptrdiff_t>(openingCutters)) {
                    ++context.counts.openingsCut;
                }
            }
        }
        for (std::size_t i = 0; i < openingCutters; ++i) {
            if (!cutters[i].failed) {
                for (const OpeningBuild& o : floor.openings) {
                    if (o.id == cutters[i].id && !o.threshold.empty()) {
                        thresholdOpenings.push_back(&o);
                    }
                }
            }
        }
        if (!thresholdOpenings.empty()) {
            makeThresholds(context, plan, f, thresholdOpenings);
        }
    }

    // The slot the cut faces of a break take: the one most of its wall's outside faces show, else the one most of the
    // wall's faces show, else the plain outside wall's.
    static std::string breakSlot(const BuildPlan& plan, std::size_t f, const Id& wall) {
        const FloorBuild& floor = plan.floors[f];
        const FloorMaterials* materials = nativesteps::materialsOf(plan, floor.id);
        std::map<std::string, int> outside;
        std::map<std::string, int> all;
        const auto count = [&](const WallRing& ring) {
            for (const WallEdge& edge : ring.edges) {
                if (!edge.side || edge.wall != wall) {
                    continue;
                }
                const std::string slot = nativesteps::edgeSlotOf(edge, materials);
                ++all[slot];
                if (edge.room.empty()) {
                    ++outside[slot];
                }
            }
        };
        for (const WallSolid& solid : floor.wallSolids) {
            count(solid.outline);
            for (const WallRing& hole : solid.holes) {
                count(hole);
            }
        }
        std::string best(kBreakFallbackSlot);
        int most = 0;
        for (const auto& [slot, n] : outside.empty() ? all : outside) {
            if (n > most) {
                most = n;
                best = slot;
            }
        }
        return best;
    }

    static void makeThresholds(NativeBuildContext& context, const BuildPlan& plan, std::size_t f,
                               const std::vector<const OpeningBuild*>& openings) {
        const FloorBuild& floor = plan.floors[f];
        nativekit::Soup soup;
        for (const OpeningBuild* o : openings) {
            const std::string slot = thresholdSlot(plan, f, o->id);
            const double z = floor.elevation + o->sill;
            for (const Tri& t : nativekit::triangulate({o->threshold})) {
                const Vec2 a = o->threshold[t[0]];
                const Vec2 b = o->threshold[t[1]];
                const Vec2 c = o->threshold[t[2]];
                soup.triangle({a.x, a.y, z}, {b.x, b.y, z}, {c.x, c.y, z}, slot);
            }
        }
        if (soup.empty()) {
            return;
        }
        NativeWorkObject object;
        object.object = floor.id + "_Thresholds";
        object.kind = "thresholds";
        object.id = floor.id;
        object.floor = floor.id;
        object.group = "shell";
        object.mesh = soup.take(object.object);
        object.mesh.uvs.emplace_back();
        for (const Float3& p : object.mesh.positions) {
            object.mesh.uvs[0].push_back({p.x, p.y});
        }
        context.objects.push_back(std::move(object));
    }
};

const NativeStepRegistrar kOpeningsRegistrar(std::make_unique<OpeningsStep>());

}

bool nativekit::cutKitSolid(const NativeMesh& solid, const std::vector<KitCutOpening>& openings, NativeMesh& out, std::vector<Id>& failed) {
    std::vector<Cutter> cutters;
    const std::uint32_t total = static_cast<std::uint32_t>(openings.size());
    const std::uint32_t firstId = total > 0 ? Manifold::ReserveIDs(total) : 0u;
    std::uint32_t next = firstId;
    for (const KitCutOpening& item : openings) {
        const OpeningBuild& o = *item.opening;
        Cutter c;
        c.id = o.id;
        c.wall = o.wall;
        c.slot = item.slot;
        c.partial = true;
        c.runId = next++;
        c.expected = polygonArea(o.outline) * o.thickness;
        if (o.cutter.right.size() >= 3 && o.cutter.right.size() == o.cutter.left.size()) {
            const std::vector<Vec2> flat = flatOf(o.cutter.right, o.centre, o.tangent);
            c.solid = Manifold(cutterGl(o.cutter.right, o.cutter.left, flat, o.tangent, c.runId));
        }
        cutters.push_back(std::move(c));
    }
    NativeBuildContext context;
    CutOutcome outcome = cutWalls(solid, cutters, context, {}, {});
    if (!outcome.ok) {
        return false;
    }
    out = std::move(outcome.mesh);
    for (const Cutter& c : cutters) {
        if (c.failed) {
            failed.push_back(c.id);
        }
    }
    return true;
}

}

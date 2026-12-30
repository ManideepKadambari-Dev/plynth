#include "plynth/core/native/NativeOverlap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <tuple>

namespace plynth {

namespace {

struct Tri {
    std::array<double, 3> p[3];
    std::array<double, 3> n{};
    double d = 0.0;
    double u0 = 0.0, u1 = 0.0, v0 = 0.0, v1 = 0.0;
    std::size_t instance = 0;
    int drop = 2; // the axis left out when the triangle is flattened
};

using P2 = std::array<double, 2>;

P2 flat(const Tri& t, int k)
{
    const int a = (t.drop + 1) % 3;
    const int b = (t.drop + 2) % 3;
    return {t.p[k][static_cast<std::size_t>(a)], t.p[k][static_cast<std::size_t>(b)]};
}

double area2(const std::vector<P2>& poly)
{
    double s = 0.0;
    for (std::size_t i = 0; i < poly.size(); ++i) {
        const P2& a = poly[i];
        const P2& b = poly[(i + 1) % poly.size()];
        s += a[0] * b[1] - a[1] * b[0];
    }
    return s / 2.0;
}

// The area two flattened triangles share, by clipping one with the edges of the other.
double sharedArea(const Tri& a, const Tri& b)
{
    std::vector<P2> subject{flat(a, 0), flat(a, 1), flat(a, 2)};
    std::vector<P2> clip{flat(b, 0), flat(b, 1), flat(b, 2)};
    if (area2(subject) < 0.0) std::reverse(subject.begin(), subject.end());
    if (area2(clip) < 0.0) std::reverse(clip.begin(), clip.end());
    for (std::size_t e = 0; e < 3 && !subject.empty(); ++e) {
        const P2 c0 = clip[e];
        const P2 c1 = clip[(e + 1) % 3];
        const auto side = [&](const P2& p) { return (c1[0] - c0[0]) * (p[1] - c0[1]) - (c1[1] - c0[1]) * (p[0] - c0[0]); };
        std::vector<P2> out;
        for (std::size_t i = 0; i < subject.size(); ++i) {
            const P2 cur = subject[i];
            const P2 prev = subject[(i + subject.size() - 1) % subject.size()];
            const double sc = side(cur);
            const double sp = side(prev);
            if ((sc >= 0.0) != (sp >= 0.0)) {
                const double t = sp / (sp - sc);
                out.push_back({prev[0] + (cur[0] - prev[0]) * t, prev[1] + (cur[1] - prev[1]) * t});
            }
            if (sc >= 0.0) out.push_back(cur);
        }
        subject = std::move(out);
    }
    if (subject.size() < 3) return 0.0;
    return std::fabs(area2(subject));
}

} // namespace

// Flattens every triangle of every part into the world, groups them by plane, and measures the overlap of the
// triangles that share a plane and a facing and belong to different parts.
OverlapReport findOverlaps(const NativeScene& scene, const OverlapOptions& options)
{
    OverlapReport report;
    std::vector<Tri> tris;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const NativeInstance& inst = scene.instances[i];
        if (inst.mesh >= scene.meshes.size()) continue;
        if (std::find(options.skipKinds.begin(), options.skipKinds.end(), inst.kind) != options.skipKinds.end()) continue;
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        const NativeMatrix& m = inst.transform;
        std::vector<std::array<double, 3>> world(mesh.positions.size());
        for (std::size_t k = 0; k < world.size(); ++k) {
            const Float3& p = mesh.positions[k];
            world[k] = {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
                        m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
        }
        for (std::size_t k = 0; k + 2 < mesh.indices.size(); k += 3) {
            Tri t;
            t.instance = i;
            for (std::size_t c = 0; c < 3; ++c) t.p[c] = world[mesh.indices[k + c]];
            const std::array<double, 3> e1{t.p[1][0] - t.p[0][0], t.p[1][1] - t.p[0][1], t.p[1][2] - t.p[0][2]};
            const std::array<double, 3> e2{t.p[2][0] - t.p[0][0], t.p[2][1] - t.p[0][1], t.p[2][2] - t.p[0][2]};
            std::array<double, 3> n{e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
            const double len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (len < 2e-6) continue;
            for (double& v : n) v /= len;
            t.n = n;
            t.d = n[0] * t.p[0][0] + n[1] * t.p[0][1] + n[2] * t.p[0][2];
            t.drop = std::fabs(n[0]) >= std::fabs(n[1]) && std::fabs(n[0]) >= std::fabs(n[2]) ? 0 : (std::fabs(n[1]) >= std::fabs(n[2]) ? 1 : 2);
            t.u0 = t.v0 = 1e300;
            t.u1 = t.v1 = -1e300;
            for (int c = 0; c < 3; ++c) {
                const P2 f = flat(t, c);
                t.u0 = std::min(t.u0, f[0]);
                t.u1 = std::max(t.u1, f[0]);
                t.v0 = std::min(t.v0, f[1]);
                t.v1 = std::max(t.v1, f[1]);
            }
            tris.push_back(t);
        }
    }
    report.triangles = static_cast<long long>(tris.size());

    // Group by facing (rounded normal), then walk each group in plane order.
    std::map<std::tuple<int, int, int>, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < tris.size(); ++i) {
        const auto& n = tris[i].n;
        groups[{static_cast<int>(std::lround(n[0] * 1000.0)), static_cast<int>(std::lround(n[1] * 1000.0)),
                static_cast<int>(std::lround(n[2] * 1000.0))}]
            .push_back(i);
    }

    struct Key {
        std::size_t a, b;
        bool operator<(const Key& o) const { return std::tie(a, b) < std::tie(o.a, o.b); }
    };
    std::map<Key, OverlapPair> pairs;
    for (auto& entry : groups) {
        std::vector<std::size_t>& ids = entry.second;
        std::sort(ids.begin(), ids.end(), [&](std::size_t x, std::size_t y) { return tris[x].d < tris[y].d; });
        std::size_t begin = 0;
        while (begin < ids.size()) {
            std::size_t end = begin + 1;
            while (end < ids.size() && tris[ids[end]].d - tris[ids[end - 1]].d <= options.tolerance) ++end;
            if (end - begin > 1) {
                std::vector<std::size_t> cluster(ids.begin() + static_cast<long>(begin), ids.begin() + static_cast<long>(end));
                std::sort(cluster.begin(), cluster.end(), [&](std::size_t x, std::size_t y) { return tris[x].u0 < tris[y].u0; });
                for (std::size_t i = 0; i < cluster.size(); ++i) {
                    const Tri& a = tris[cluster[i]];
                    for (std::size_t j = i + 1; j < cluster.size(); ++j) {
                        const Tri& b = tris[cluster[j]];
                        if (b.u0 >= a.u1) break;
                        if (a.instance == b.instance) continue;
                        if (b.v0 >= a.v1 || a.v0 >= b.v1) continue;
                        if (std::fabs(a.d - b.d) > options.tolerance) continue;
                        const double projected = sharedArea(a, b);
                        const double area = projected / std::max(std::fabs(a.n[static_cast<std::size_t>(a.drop)]), 1e-6);
                        if (area < 1e-7) continue;
                        const std::size_t lo = std::min(a.instance, b.instance);
                        const std::size_t hi = std::max(a.instance, b.instance);
                        OverlapPair& pair = pairs[{lo, hi}];
                        pair.area += area;
                        ++pair.faces;
                        pair.normal = a.n;
                        for (const Tri* t : {&a, &b}) {
                            for (int c = 0; c < 3; ++c) {
                                for (std::size_t axis = 0; axis < 3; ++axis) {
                                    pair.bounds[axis] = std::min(pair.bounds[axis], t->p[c][axis]);
                                    pair.bounds[axis + 3] = std::max(pair.bounds[axis + 3], t->p[c][axis]);
                                }
                            }
                        }
                        pair.horizontal = std::fabs(a.n[2]) > 0.999;
                        pair.height = pair.horizontal ? a.p[0][2] : a.d;
                    }
                }
            }
            begin = end;
        }
    }

    std::map<std::string, double> kinds;
    std::vector<OverlapPair> list;
    for (auto& entry : pairs) {
        OverlapPair pair = entry.second;
        if (pair.area < options.minArea) continue;
        const NativeInstance& a = scene.instances[entry.first.a];
        const NativeInstance& b = scene.instances[entry.first.b];
        pair.objectA = a.object;
        pair.kindA = a.kind;
        pair.objectB = b.object;
        pair.kindB = b.kind;
        report.overlapping += pair.faces;
        report.area += pair.area;
        std::string k1 = a.kind, k2 = b.kind;
        if (k2 < k1) std::swap(k1, k2);
        kinds[k1 + " + " + k2] += pair.area;
        list.push_back(std::move(pair));
    }
    std::sort(list.begin(), list.end(), [](const OverlapPair& x, const OverlapPair& y) { return x.area > y.area; });
    if (list.size() > options.maxPairs) list.resize(options.maxPairs);
    report.pairs = std::move(list);
    for (const auto& k : kinds) report.kindPairs.push_back(k);
    std::sort(report.kindPairs.begin(), report.kindPairs.end(), [](const auto& x, const auto& y) { return x.second > y.second; });
    return report;
}

}

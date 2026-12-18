#include "plynth/core/native/Parity.h"

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace plynth {

namespace {

struct P3 {
    double x = 0, y = 0, z = 0;
};

P3 operator+(P3 a, P3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
P3 operator-(P3 a, P3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
P3 operator*(P3 a, double k) { return {a.x * k, a.y * k, a.z * k}; }
double dot(P3 a, P3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
P3 cross(P3 a, P3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double length(P3 a) { return std::sqrt(dot(a, a)); }

using Tri = std::array<P3, 3>;

P3 apply(const NativeMatrix& m, const Float3& p) {
    return {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
            m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
}

struct Box {
    P3 lo{1e300, 1e300, 1e300};
    P3 hi{-1e300, -1e300, -1e300};
    bool empty() const { return lo.x > hi.x; }
    void add(P3 p) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
};

// Everything one part kind holds in one scene.
struct KindData {
    long long instances = 0;
    long long triangles = 0;
    std::vector<Tri> tris;
    Box box;
    std::map<std::size_t, long long> meshCounts; // mesh index -> instances
};

using Kinds = std::map<std::string, KindData>;

Kinds collectKinds(const NativeScene& scene) {
    Kinds kinds;
    for (const auto& instance : scene.instances) {
        if (instance.mesh >= scene.meshes.size())
            continue;
        const NativeMesh& mesh = scene.meshes[instance.mesh];
        KindData& data = kinds[instance.kind];
        ++data.instances;
        ++data.meshCounts[instance.mesh];
        for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            const auto a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
            if (a >= mesh.positions.size() || b >= mesh.positions.size() || c >= mesh.positions.size())
                continue;
            Tri t{apply(instance.transform, mesh.positions[a]), apply(instance.transform, mesh.positions[b]),
                  apply(instance.transform, mesh.positions[c])};
            for (const auto& p : t)
                data.box.add(p);
            data.tris.push_back(t);
        }
        data.triangles = static_cast<long long>(data.tris.size());
    }
    return kinds;
}

std::string text(const char* pattern, double a, double b = 0.0, double c = 0.0) {
    char buffer[256];
    std::snprintf(buffer, sizeof buffer, pattern, a, b, c);
    return buffer;
}

std::string kindLabel(const std::string& kind) {
    return kind.empty() ? "items" : kind;
}

void add(ParityReport& report, std::string check, std::string kind, double value, double limit, bool passed,
         std::string message) {
    report.checks.push_back({std::move(check), std::move(kind), value, limit, passed, std::move(message)});
}

// Rebuilds the passed and failed kind lists from the checks, each name once in order of first use.
void updateKinds(ParityReport& report) {
    report.passedKinds.clear();
    report.failedKinds.clear();
    std::vector<std::string> order;
    std::map<std::string, bool> failed;
    for (const auto& check : report.checks) {
        if (!failed.count(check.kind)) {
            order.push_back(check.kind);
            failed[check.kind] = false;
        }
        if (!check.passed)
            failed[check.kind] = true;
    }
    for (const auto& kind : order)
        (failed[kind] ? report.failedKinds : report.passedKinds).push_back(kind);
    report.passed = report.failedKinds.empty();
}

// Closest point distance squared from p to a triangle.
double distanceSquared(P3 p, const Tri& t) {
    const P3 a = t[0], b = t[1], c = t[2];
    const P3 ab = b - a, ac = c - a, ap = p - a;
    const double d1 = dot(ab, ap), d2 = dot(ac, ap);
    auto sq = [&](P3 q) { const P3 d = p - q; return dot(d, d); };
    if (d1 <= 0 && d2 <= 0)
        return sq(a);
    const P3 bp = p - b;
    const double d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3)
        return sq(b);
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) {
        const double v = d1 / (d1 - d3);
        return sq(a + ab * v);
    }
    const P3 cp = p - c;
    const double d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6)
        return sq(c);
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) {
        const double w = d2 / (d2 - d6);
        return sq(a + ac * w);
    }
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
        const double w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return sq(b + (c - b) * w);
    }
    const double denom = 1.0 / (va + vb + vc);
    const double v = vb * denom, w = vc * denom;
    return sq(a + ab * v + ac * w);
}

// A uniform grid over triangles for nearest surface queries.
class TriGrid {
public:
    explicit TriGrid(const std::vector<Tri>& tris) : tris_(tris) {
        Box box;
        for (const auto& t : tris)
            for (const auto& p : t)
                box.add(p);
        if (box.empty())
            return;
        lo_ = box.lo;
        const double extent[3] = {box.hi.x - box.lo.x, box.hi.y - box.lo.y, box.hi.z - box.lo.z};
        dim_ = std::clamp(static_cast<int>(std::cbrt(static_cast<double>(tris.size()))), 1, 48);
        double minCell = 1e300;
        for (int a = 0; a < 3; ++a) {
            cell_[a] = std::max(extent[a], 1e-6) / dim_;
            minCell = std::min(minCell, cell_[a]);
        }
        minCell_ = minCell;
        cells_.assign(static_cast<std::size_t>(dim_) * dim_ * dim_, {});
        for (std::size_t i = 0; i < tris.size(); ++i) {
            Box tb;
            for (const auto& p : tris[i])
                tb.add(p);
            int lo[3], hi[3];
            index(tb.lo, lo);
            index(tb.hi, hi);
            for (int z = lo[2]; z <= hi[2]; ++z)
                for (int y = lo[1]; y <= hi[1]; ++y)
                    for (int x = lo[0]; x <= hi[0]; ++x)
                        cells_[(static_cast<std::size_t>(z) * dim_ + y) * dim_ + x].push_back(static_cast<std::uint32_t>(i));
        }
    }

    // The distance from p to the nearest triangle. Infinity with no triangles.
    double nearest(P3 p) const {
        if (cells_.empty())
            return 1e300;
        int c[3];
        index(p, c);
        double best = 1e300;
        for (int ring = 0; ring <= dim_; ++ring) {
            for (int z = c[2] - ring; z <= c[2] + ring; ++z)
                for (int y = c[1] - ring; y <= c[1] + ring; ++y)
                    for (int x = c[0] - ring; x <= c[0] + ring; ++x) {
                        if (std::max({std::abs(x - c[0]), std::abs(y - c[1]), std::abs(z - c[2])}) != ring)
                            continue;
                        if (x < 0 || y < 0 || z < 0 || x >= dim_ || y >= dim_ || z >= dim_)
                            continue;
                        for (std::uint32_t i : cells_[(static_cast<std::size_t>(z) * dim_ + y) * dim_ + x])
                            best = std::min(best, distanceSquared(p, tris_[i]));
                    }
            if (best < 1e299 && std::sqrt(best) <= ring * minCell_)
                break;
        }
        return std::sqrt(best);
    }

private:
    void index(P3 p, int out[3]) const {
        const double v[3] = {p.x - lo_.x, p.y - lo_.y, p.z - lo_.z};
        for (int a = 0; a < 3; ++a)
            out[a] = std::clamp(static_cast<int>(std::floor(v[a] / cell_[a])), 0, dim_ - 1);
    }

    const std::vector<Tri>& tris_;
    P3 lo_;
    double cell_[3] = {1, 1, 1};
    double minCell_ = 1;
    int dim_ = 1;
    std::vector<std::vector<std::uint32_t>> cells_;
};

// The largest distance from the sample points of one surface to another surface.
double directedHausdorff(const std::vector<Tri>& from, const TriGrid& to) {
    constexpr std::size_t kMaxTriangles = 60000;
    const std::size_t stride = std::max<std::size_t>(1, (from.size() + kMaxTriangles - 1) / kMaxTriangles);
    double worst = 0.0;
    for (std::size_t i = 0; i < from.size(); i += stride) {
        const Tri& t = from[i];
        const P3 samples[7] = {t[0], t[1], t[2], (t[0] + t[1] + t[2]) * (1.0 / 3.0), (t[0] + t[1]) * 0.5, (t[1] + t[2]) * 0.5,
                               (t[2] + t[0]) * 0.5};
        for (const auto& p : samples)
            worst = std::max(worst, to.nearest(p));
    }
    return worst;
}

double hausdorff(const std::vector<Tri>& a, const std::vector<Tri>& b) {
    if (a.empty() || b.empty())
        return 0.0;
    const TriGrid gridA(a), gridB(b);
    return std::max(directedHausdorff(a, gridB), directedHausdorff(b, gridA));
}

struct EdgeKey {
    std::array<long long, 6> v{};
    bool operator==(const EdgeKey&) const = default;
};

struct EdgeKeyHash {
    std::size_t operator()(const EdgeKey& k) const {
        std::size_t h = 1469598103934665603ULL;
        for (long long x : k.v)
            h = (h ^ static_cast<std::size_t>(x)) * 1099511628211ULL;
        return h;
    }
};

std::array<long long, 3> quantize(P3 p) {
    return {std::llround(p.x * 1000.0), std::llround(p.y * 1000.0), std::llround(p.z * 1000.0)};
}

// The edges between two faces that meet at more than 30 degrees.
std::unordered_set<EdgeKey, EdgeKeyHash> hardEdges(const std::vector<Tri>& tris) {
    struct Seen {
        P3 normal;
        int count = 0;
        bool hard = false;
    };
    std::unordered_map<EdgeKey, Seen, EdgeKeyHash> edges;
    const double cosLimit = std::cos(30.0 * 3.14159265358979323846 / 180.0);
    for (const auto& t : tris) {
        P3 n = cross(t[1] - t[0], t[2] - t[0]);
        const double len = length(n);
        if (len < 1e-12)
            continue;
        n = n * (1.0 / len);
        for (int e = 0; e < 3; ++e) {
            auto a = quantize(t[e]), b = quantize(t[(e + 1) % 3]);
            if (b < a)
                std::swap(a, b);
            if (a == b)
                continue;
            EdgeKey key;
            for (int i = 0; i < 3; ++i) {
                key.v[i] = a[i];
                key.v[3 + i] = b[i];
            }
            Seen& seen = edges[key];
            if (seen.count == 0)
                seen.normal = n;
            else if (seen.count == 1 && dot(seen.normal, n) < cosLimit)
                seen.hard = true;
            ++seen.count;
        }
    }
    std::unordered_set<EdgeKey, EdgeKeyHash> out;
    for (const auto& [key, seen] : edges)
        if (seen.hard && seen.count == 2)
            out.insert(key);
    return out;
}

// Overlap share of the second UV set of the meshes of a kind: pixels covered twice over pixels covered, summed.
bool lightmapOverlap(const NativeScene& scene, const KindData& data, double& share) {
    constexpr int kRes = 256;
    long long covered = 0, twice = 0;
    bool any = false;
    for (const auto& [index, count] : data.meshCounts) {
        (void)count;
        const NativeMesh& mesh = scene.meshes[index];
        if (mesh.uvs.size() < 2 || mesh.uvs[1].size() != mesh.positions.size())
            continue;
        any = true;
        std::vector<unsigned char> grid(static_cast<std::size_t>(kRes) * kRes, 0);
        const auto& uv = mesh.uvs[1];
        for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            const auto ia = mesh.indices[i], ib = mesh.indices[i + 1], ic = mesh.indices[i + 2];
            if (ia >= uv.size() || ib >= uv.size() || ic >= uv.size())
                continue;
            const double ax = uv[ia].x, ay = uv[ia].y, bx = uv[ib].x, by = uv[ib].y, cx = uv[ic].x, cy = uv[ic].y;
            const double det = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
            if (std::abs(det) < 1e-14)
                continue;
            const int x0 = std::max(0, static_cast<int>(std::floor(std::min({ax, bx, cx}) * kRes - 0.5)));
            const int x1 = std::min(kRes - 1, static_cast<int>(std::ceil(std::max({ax, bx, cx}) * kRes - 0.5)));
            const int y0 = std::max(0, static_cast<int>(std::floor(std::min({ay, by, cy}) * kRes - 0.5)));
            const int y1 = std::min(kRes - 1, static_cast<int>(std::ceil(std::max({ay, by, cy}) * kRes - 0.5)));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const double px = (x + 0.5) / kRes, py = (y + 0.5) / kRes;
                    const double w1 = ((by - cy) * (px - cx) + (cx - bx) * (py - cy)) / det;
                    const double w2 = ((cy - ay) * (px - cx) + (ax - cx) * (py - cy)) / det;
                    const double w3 = 1.0 - w1 - w2;
                    if (w1 > 1e-9 && w2 > 1e-9 && w3 > 1e-9) {
                        unsigned char& cell = grid[static_cast<std::size_t>(y) * kRes + x];
                        if (cell < 2)
                            ++cell;
                    }
                }
        }
        for (unsigned char cell : grid) {
            if (cell >= 1)
                ++covered;
            if (cell >= 2)
                ++twice;
        }
    }
    share = covered > 0 ? static_cast<double>(twice) / static_cast<double>(covered) : 0.0;
    return any;
}

// UV density per slot of a kind: square root of the UV area over the surface area, weighted by instances.
std::map<std::string, double> slotDensities(const NativeScene& scene, const KindData& data) {
    std::map<std::string, std::pair<double, double>> sums;
    for (const auto& [index, count] : data.meshCounts) {
        const NativeMesh& mesh = scene.meshes[index];
        if (mesh.uvs.empty() || mesh.uvs[0].size() != mesh.positions.size())
            continue;
        for (const auto& sub : mesh.submeshes) {
            double uvArea = 0.0, area = 0.0;
            const std::size_t end = std::min<std::size_t>(mesh.indices.size(), std::size_t(sub.firstIndex) + sub.indexCount);
            for (std::size_t i = sub.firstIndex; i + 2 < end; i += 3) {
                const auto a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
                if (a >= mesh.positions.size() || b >= mesh.positions.size() || c >= mesh.positions.size())
                    continue;
                const P3 pa{mesh.positions[a].x, mesh.positions[a].y, mesh.positions[a].z};
                const P3 pb{mesh.positions[b].x, mesh.positions[b].y, mesh.positions[b].z};
                const P3 pc{mesh.positions[c].x, mesh.positions[c].y, mesh.positions[c].z};
                area += 0.5 * length(cross(pb - pa, pc - pa));
                const auto& uv = mesh.uvs[0];
                const double e1x = uv[b].x - uv[a].x, e1y = uv[b].y - uv[a].y, e2x = uv[c].x - uv[a].x, e2y = uv[c].y - uv[a].y;
                uvArea += 0.5 * std::abs(e1x * e2y - e1y * e2x);
            }
            auto& sum = sums[sub.slot];
            sum.first += uvArea * static_cast<double>(count);
            sum.second += area * static_cast<double>(count);
        }
    }
    std::map<std::string, double> out;
    for (const auto& [slot, sum] : sums)
        if (sum.second > 1e-12 && sum.first > 0.0)
            out[slot] = std::sqrt(sum.first / sum.second);
    return out;
}

}

std::vector<ParityCamera> parityCameras(const NativeScene& scene) {
    Box box;
    for (const auto& instance : scene.instances) {
        if (instance.mesh >= scene.meshes.size())
            continue;
        const NativeMesh& mesh = scene.meshes[instance.mesh];
        for (int corner = 0; corner < 8; ++corner) {
            const Float3 p{(corner & 1) ? mesh.boundsMax.x : mesh.boundsMin.x, (corner & 2) ? mesh.boundsMax.y : mesh.boundsMin.y,
                           (corner & 4) ? mesh.boundsMax.z : mesh.boundsMin.z};
            box.add(apply(instance.transform, p));
        }
    }
    std::vector<ParityCamera> cameras;
    if (box.empty())
        return cameras;
    const P3 centre = (box.lo + box.hi) * 0.5;
    const double radius = std::max(0.5 * length(box.hi - box.lo), 1.0);
    ParityCamera proto;
    const double fov = proto.fovDegrees;
    const double distance = 1.05 * radius / std::sin(0.5 * fov * 3.14159265358979323846 / 180.0);
    auto make = [&](const char* name, P3 offset) {
        ParityCamera camera;
        camera.name = name;
        camera.position = {centre.x + offset.x, centre.y + offset.y, centre.z + offset.z};
        camera.target = {centre.x, centre.y, centre.z};
        camera.fovDegrees = fov;
        cameras.push_back(std::move(camera));
    };
    make("front", {0, -distance, 0});
    make("back", {0, distance, 0});
    make("left", {-distance, 0, 0});
    make("right", {distance, 0, 0});
    make("top", {0, -distance * 0.01, distance});
    make("corner", {-distance * 0.7071, -distance * 0.7071, distance * 0.35});
    for (const auto& floor : scene.floors) {
        ParityCamera camera;
        camera.name = "inside_" + floor.id;
        camera.position = {centre.x, centre.y, floor.elevation + 1.6};
        camera.target = {centre.x + 1.0, centre.y, floor.elevation + 1.6};
        camera.fovDegrees = fov;
        cameras.push_back(std::move(camera));
    }
    return cameras;
}

ParityReport compareScenes(const NativeScene& blender, const NativeScene& native, const ParityLimits& limits) {
    ParityReport report;
    const Kinds b = collectKinds(blender);
    const Kinds n = collectKinds(native);
    std::set<std::string> names;
    for (const auto& entry : b)
        names.insert(entry.first);
    for (const auto& entry : n)
        names.insert(entry.first);

    for (const auto& kind : names) {
        const std::string label = kindLabel(kind);
        const auto bi = b.find(kind);
        const auto ni = n.find(kind);
        if (bi == b.end() || ni == n.end()) {
            const bool missingNative = ni == n.end();
            add(report, "counts", kind, 1.0, 0.0, false,
                std::string("The ") + label + (missingNative ? " parts are missing from the native build."
                                                             : " parts are only in the native build."));
            continue;
        }
        const KindData& bd = bi->second;
        const KindData& nd = ni->second;

        const double triangleDiff = bd.triangles > 0
                                        ? std::abs(static_cast<double>(nd.triangles - bd.triangles)) / static_cast<double>(bd.triangles)
                                        : (nd.triangles > 0 ? 1.0 : 0.0);
        add(report, "counts", kind, triangleDiff, limits.triangleRatio, triangleDiff <= limits.triangleRatio,
            "The " + label + " have " + std::to_string(nd.triangles) + " triangles native and " + std::to_string(bd.triangles) +
                " in Blender.");
        if (bd.instances != nd.instances)
            add(report, "counts", kind, std::abs(static_cast<double>(nd.instances - bd.instances)), 0.0, false,
                "The " + label + " have " + std::to_string(nd.instances) + " objects native and " + std::to_string(bd.instances) +
                    " in Blender.");

        if (!bd.box.empty() && !nd.box.empty()) {
            const double d[6] = {std::abs(bd.box.lo.x - nd.box.lo.x), std::abs(bd.box.lo.y - nd.box.lo.y),
                                 std::abs(bd.box.lo.z - nd.box.lo.z), std::abs(bd.box.hi.x - nd.box.hi.x),
                                 std::abs(bd.box.hi.y - nd.box.hi.y), std::abs(bd.box.hi.z - nd.box.hi.z)};
            const double worst = *std::max_element(d, d + 6);
            add(report, "bounds", kind, worst, limits.boundsMetres, worst <= limits.boundsMetres,
                "The bounds of the " + label + " differ by up to " + text("%.4f", worst) + " m, the limit is " +
                    text("%.4f", limits.boundsMetres) + " m.");

            const double h = hausdorff(bd.tris, nd.tris);
            add(report, "hausdorff", kind, h, limits.hausdorffMetres, h <= limits.hausdorffMetres,
                "The surfaces of the " + label + " are up to " + text("%.4f", h) + " m apart, the limit is " +
                    text("%.4f", limits.hausdorffMetres) + " m.");
        }

        double nativeShare = 0.0, blenderShare = 0.0;
        const bool nativeHas = lightmapOverlap(native, nd, nativeShare);
        const bool blenderHas = lightmapOverlap(blender, bd, blenderShare);
        if (nativeHas || blenderHas) {
            if (!nativeHas) {
                add(report, "uv_overlap", kind, 1.0, limits.uvOverlap, false,
                    "The " + label + " have no lightmap UVs native, Blender has them.");
            } else {
                add(report, "uv_overlap", kind, nativeShare, limits.uvOverlap, nativeShare <= limits.uvOverlap,
                    "The lightmap UVs of the " + label + " overlap on " + text("%.2f", nativeShare * 100.0) + " percent of their area.");
            }
        }

        const auto bDensity = slotDensities(blender, bd);
        const auto nDensity = slotDensities(native, nd);
        double worstDensity = 0.0;
        std::string worstSlot;
        bool compared = false;
        for (const auto& [slot, value] : bDensity) {
            const auto other = nDensity.find(slot);
            if (other == nDensity.end() || value <= 0.0)
                continue;
            compared = true;
            const double diff = std::abs(other->second - value) / value;
            if (diff >= worstDensity) {
                worstDensity = diff;
                worstSlot = slot;
            }
        }
        if (compared)
            add(report, "texel_density", kind, worstDensity, limits.texelDensityRatio, worstDensity <= limits.texelDensityRatio,
                "The texture scale of " + worstSlot + " on the " + label + " differs by " + text("%.1f", worstDensity * 100.0) +
                    " percent.");

        if (!bd.tris.empty() && !nd.tris.empty()) {
            const auto hb = hardEdges(bd.tris);
            const auto hn = hardEdges(nd.tris);
            std::size_t same = 0;
            for (const auto& key : hb)
                if (hn.count(key))
                    ++same;
            const std::size_t all = hb.size() + hn.size() - same;
            const double share = all > 0 ? static_cast<double>(all - same) / static_cast<double>(all) : 0.0;
            add(report, "hard_edges", kind, share, limits.hardEdges, share <= limits.hardEdges,
                text("%.1f", share * 100.0) + " percent of the hard edges of the " + label + " differ.");
        }
    }
    updateKinds(report);
    return report;
}

namespace {

bool readPicture(const std::filesystem::path& file, cv::Mat& out) {
    std::ifstream in(file, std::ios::binary);
    if (!in)
        return false;
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty())
        return false;
    out = cv::imdecode(bytes, cv::IMREAD_UNCHANGED);
    if (!out.empty() && out.depth() == CV_16U) {
        cv::Mat eight;
        out.convertTo(eight, CV_8U, 1.0 / 257.0);
        out = eight;
    }
    return !out.empty();
}

// Pixels the building covers: the alpha when there is one, else any pixel unlike the top left corner.
cv::Mat coverage(const cv::Mat& picture) {
    cv::Mat mask(picture.rows, picture.cols, CV_8UC1, cv::Scalar(0));
    if (picture.channels() == 4) {
        for (int y = 0; y < picture.rows; ++y)
            for (int x = 0; x < picture.cols; ++x)
                mask.at<unsigned char>(y, x) = picture.at<cv::Vec4b>(y, x)[3] > 8 ? 1 : 0;
        return mask;
    }
    cv::Mat colour;
    if (picture.channels() == 1)
        cv::cvtColor(picture, colour, cv::COLOR_GRAY2BGR);
    else
        colour = picture;
    const cv::Vec3b corner = colour.at<cv::Vec3b>(0, 0);
    for (int y = 0; y < colour.rows; ++y)
        for (int x = 0; x < colour.cols; ++x) {
            const cv::Vec3b p = colour.at<cv::Vec3b>(y, x);
            const int d = std::max({std::abs(p[0] - corner[0]), std::abs(p[1] - corner[1]), std::abs(p[2] - corner[2])});
            mask.at<unsigned char>(y, x) = d > 8 ? 1 : 0;
        }
    return mask;
}

cv::Mat toBgr8(const cv::Mat& picture) {
    cv::Mat out;
    if (picture.channels() == 4)
        cv::cvtColor(picture, out, cv::COLOR_BGRA2BGR);
    else if (picture.channels() == 1)
        cv::cvtColor(picture, out, cv::COLOR_GRAY2BGR);
    else
        out = picture;
    if (out.depth() == CV_16U) {
        cv::Mat eight;
        out.convertTo(eight, CV_8U, 1.0 / 257.0);
        return eight;
    }
    return out;
}

}

Status comparePictures(const std::filesystem::path& blenderPicture, const std::filesystem::path& nativePicture,
                       std::string_view camera, const ParityLimits& limits, ParityReport& report) {
    cv::Mat blender, native;
    if (!readPicture(blenderPicture, blender))
        return fail(ErrorCode::CannotRead, "The picture " + blenderPicture.generic_string() + " could not be read.");
    if (!readPicture(nativePicture, native))
        return fail(ErrorCode::CannotRead, "The picture " + nativePicture.generic_string() + " could not be read.");
    if (blender.size() != native.size())
        return fail(ErrorCode::InvalidValue, "The two pictures of " + std::string(camera) + " are not the same size.");

    const cv::Mat maskB = coverage(blender), maskN = coverage(native);
    long long both = 0, either = 0;
    for (int y = 0; y < maskB.rows; ++y)
        for (int x = 0; x < maskB.cols; ++x) {
            const bool a = maskB.at<unsigned char>(y, x) != 0, c = maskN.at<unsigned char>(y, x) != 0;
            both += (a && c) ? 1 : 0;
            either += (a || c) ? 1 : 0;
        }
    const double iou = either > 0 ? static_cast<double>(both) / static_cast<double>(either) : 1.0;

    cv::Mat floatB, floatN, labB, labN;
    toBgr8(blender).convertTo(floatB, CV_32FC3, 1.0 / 255.0);
    toBgr8(native).convertTo(floatN, CV_32FC3, 1.0 / 255.0);
    cv::cvtColor(floatB, labB, cv::COLOR_BGR2Lab);
    cv::cvtColor(floatN, labN, cv::COLOR_BGR2Lab);
    double total = 0.0;
    for (int y = 0; y < labB.rows; ++y)
        for (int x = 0; x < labB.cols; ++x) {
            const cv::Vec3f p = labB.at<cv::Vec3f>(y, x), q = labN.at<cv::Vec3f>(y, x);
            const double dl = p[0] - q[0], da = p[1] - q[1], db = p[2] - q[2];
            total += std::sqrt(dl * dl + da * da + db * db);
        }
    const double pixels = static_cast<double>(labB.rows) * labB.cols;
    const double difference = std::min(1.0, pixels > 0 ? total / pixels / 100.0 : 0.0);

    const std::string name(camera);
    add(report, "picture", name, difference, limits.pictureDifference, difference <= limits.pictureDifference,
        "The pictures from " + name + " differ by " + text("%.1f", difference * 100.0) + " percent.");
    add(report, "silhouette", name, iou, limits.silhouette, iou >= limits.silhouette,
        "The outlines from " + name + " match on " + text("%.2f", iou * 100.0) + " percent.");
    updateKinds(report);
    return Status{};
}

Json parityReportToJson(const ParityReport& report) {
    Json out = Json::object();
    out["passed"] = report.passed;
    Json checks = Json::array();
    for (const auto& check : report.checks) {
        Json item = Json::object();
        item["check"] = check.check;
        item["kind"] = check.kind;
        item["value"] = check.value;
        item["limit"] = check.limit;
        item["passed"] = check.passed;
        item["message"] = check.message;
        checks.push_back(std::move(item));
    }
    out["checks"] = std::move(checks);
    out["passed_kinds"] = report.passedKinds;
    out["failed_kinds"] = report.failedKinds;
    return out;
}

}

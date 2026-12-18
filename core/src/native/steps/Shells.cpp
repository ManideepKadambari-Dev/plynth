#include "Shells.h"

#include "../NativeGeometry.h"
#include "../NativeWeld.h"
#include "StepSupport.h"

#include <manifold/manifold.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <set>

namespace plynth::nativesteps {

namespace {

using namespace nativegeo;

constexpr double kTau = 6.283185307179586476925286766559;
constexpr double kPi = 3.14159265358979323846;
constexpr int kFine = 2000;
constexpr double kBelow = 0.1;
constexpr double kGap = 0.01;
constexpr double kPane = 0.02;
constexpr double kMinSlant = 0.1;
constexpr double kMaxAlong = 50.0;
constexpr double kMitreLimit = 0.3;
constexpr double kCell = 1.0;
constexpr int kMaxSectors = 48;
constexpr int kMaxBands = 16;
constexpr std::size_t kMaxHullPoints = 60;
constexpr double kMinSpread = 0.01;
constexpr double kSmoothAngle = 35.0 * kPi / 180.0;
constexpr double kSmallRadius = 3.0;

enum Role { Outer = 0, Inner = 1, Edge = 2, Frame = 3, Glass = 4 };

using Profile = double (*)(double);

double domeProfile(double t) { return std::sqrt(std::max(0.0, 1.0 - t * t)); }
double coneProfile(double t) { return 1.0 - t; }

std::size_t at(int i) { return static_cast<std::size_t>(i); }

// How far the outline is from the centre in the direction of an angle: the farthest crossing.
double radiusAt(const PartShell& r, double theta)
{
    const double dx = std::cos(theta), dy = std::sin(theta);
    double best = 0.0;
    const std::size_t n = r.outline.size();
    for (std::size_t i = 0; i < n; ++i) {
        const Vec2 a = r.outline[i];
        const Vec2 b = r.outline[(i + 1) % n];
        const double ex = b.x - a.x, ey = b.y - a.y;
        const double det = dx * ey - dy * ex;
        if (std::fabs(det) < 1e-12) continue;
        const double ax = a.x - r.centre.x, ay = a.y - r.centre.y;
        const double t = (ax * ey - ay * ex) / det;
        const double s = (ax * dy - ay * dx) / det;
        if (t > 1e-9 && s >= -1e-9 && s <= 1.0 + 1e-9) best = std::max(best, t);
    }
    return best;
}

double meanRadius(const PartShell& r)
{
    constexpr int samples = 72;
    double sum = 0.0;
    for (int k = 0; k < samples; ++k) sum += radiusAt(r, kTau * k / samples);
    return sum / samples;
}

// The fractions t (1 at the foot, 0 at the top) of rings + 1 stations spread evenly along the length of the curve.
std::vector<double> stations(Profile profile, double radius, double rise, int rings)
{
    std::vector<double> ts(kFine + 1);
    for (int j = 0; j <= kFine; ++j) ts[at(j)] = std::sin(0.5 * kPi * (1.0 - static_cast<double>(j) / kFine));
    std::vector<double> lengths{0.0};
    for (int j = 0; j < kFine; ++j) {
        const double a = ts[at(j)], b = ts[at(j + 1)];
        lengths.push_back(lengths.back() + std::hypot((a - b) * radius, (profile(a) - profile(b)) * rise));
    }
    const double total = lengths.back();
    std::vector<double> out;
    int j = 0;
    for (int i = 0; i <= rings; ++i) {
        const double want = total * i / rings;
        while (j < kFine && lengths[at(j + 1)] < want) ++j;
        if (j >= kFine) {
            out.push_back(ts[kFine]);
        } else {
            const double span = lengths[at(j + 1)] - lengths[at(j)];
            const double f = span <= 0 ? 0.0 : (want - lengths[at(j)]) / span;
            out.push_back(ts[at(j)] + (ts[at(j + 1)] - ts[at(j)]) * f);
        }
    }
    out.front() = 1.0;
    out.back() = 0.0;
    return out;
}

// The arc length from the foot to the nearest point of the curve, for a point at distance x from the axis and height z.
class Locator {
public:
    Locator(Profile profile, double radius, double rise)
    {
        xs_.resize(kFine + 1);
        zs_.resize(kFine + 1);
        lengths_.assign(kFine + 1, 0.0);
        for (int j = 0; j <= kFine; ++j) {
            const double t = std::sin(0.5 * kPi * (1.0 - static_cast<double>(j) / kFine));
            xs_[at(j)] = t * radius;
            zs_[at(j)] = profile(t) * rise;
        }
        for (int j = 0; j < kFine; ++j) lengths_[at(j + 1)] = lengths_[at(j)] + std::hypot(xs_[at(j + 1)] - xs_[at(j)], zs_[at(j + 1)] - zs_[at(j)]);
    }

    double locate(double x, double z) const
    {
        constexpr int step = 25;
        int best = 0;
        double bestGap = 1e300;
        for (int j = 0; j <= kFine; j += step) {
            const double g = squared(j, x, z);
            if (g < bestGap) {
                bestGap = g;
                best = j;
            }
        }
        const int lo = std::max(0, best - step), hi = std::min(kFine, best + step);
        bestGap = 1e300;
        for (int j = lo; j <= hi; ++j) {
            const double g = squared(j, x, z);
            if (g < bestGap) {
                bestGap = g;
                best = j;
            }
        }
        double found = lengths_[at(best)];
        double gap = bestGap;
        for (const int other : {best - 1, best + 1}) {
            if (other < 0 || other > kFine) continue;
            const int a = std::min(other, best), b = std::max(other, best);
            const double dx = xs_[at(b)] - xs_[at(a)], dz = zs_[at(b)] - zs_[at(a)];
            const double size = dx * dx + dz * dz;
            if (size <= 0.0) continue;
            const double f = std::max(0.0, std::min(1.0, ((x - xs_[at(a)]) * dx + (z - zs_[at(a)]) * dz) / size));
            const double ex = xs_[at(a)] + dx * f - x, ez = zs_[at(a)] + dz * f - z;
            const double distance = ex * ex + ez * ez;
            if (distance < gap) {
                found = lengths_[at(a)] + (lengths_[at(b)] - lengths_[at(a)]) * f;
                gap = distance;
            }
        }
        return found;
    }

private:
    double squared(int j, double x, double z) const
    {
        const double dx = xs_[at(j)] - x, dz = zs_[at(j)] - z;
        return dx * dx + dz * dz;
    }
    std::vector<double> xs_, zs_, lengths_;
};

using Curve = std::vector<std::pair<double, double>>;

// The inner curve of an outer curve: points (r, z) from the foot to the top, moved inward by d.
Curve offsetCurve(const Curve& points, double d)
{
    const std::size_t count = points.size();
    Curve dirs, normals;
    for (std::size_t i = 0; i + 1 < count; ++i) {
        const double dr = points[i + 1].first - points[i].first, dz = points[i + 1].second - points[i].second;
        double length = std::hypot(dr, dz);
        if (length == 0.0) length = 1e-12;
        dirs.push_back({dr / length, dz / length});
        normals.push_back({dz / length, -dr / length});
    }
    Curve inner;
    for (std::size_t i = 0; i < count; ++i) {
        if (i == 0) {
            const auto n = normals.front();
            const auto e = dirs.front();
            const double s = std::fabs(e.second) > 1e-9 ? d * n.second / e.second : 0.0;
            inner.push_back({points[0].first - d * n.first + s * e.first, 0.0});
        } else if (i == count - 1) {
            const auto n = normals.back();
            const auto e = dirs.back();
            const double s = std::fabs(e.first) > 1e-9 ? d * n.first / e.first : 0.0;
            inner.push_back({0.0, points[i].second - d * n.second + s * e.second});
        } else {
            const auto na = normals[i - 1];
            const auto nb = normals[i];
            double mx = na.first + nb.first, mz = na.second + nb.second;
            double length = std::hypot(mx, mz);
            if (length == 0.0) length = 1.0;
            mx /= length;
            mz /= length;
            const double factor = d / std::max(0.3, mx * na.first + mz * na.second);
            inner.push_back({points[i].first - mx * factor, points[i].second - mz * factor});
        }
    }
    return inner;
}

struct SolidFace {
    std::vector<int> indices;
    int role = Outer; // Outer, Inner or Edge (the rim)
};

struct Solid {
    std::vector<Vec3> verts;
    std::vector<SolidFace> faces;
};

// The closed solid of a curve turned round the centre to the outline.
Solid revolvedSolid(const PartShell& r, Profile profile, int rings)
{
    const double base = r.base, rise = r.rise, thickness = r.thickness;
    const double columnStep = 3.75 * (kPi / 180.0);
    int columns = std::max({32, static_cast<int>(std::ceil(kTau / columnStep)), 2 * static_cast<int>(r.outline.size())});
    columns = std::min(columns, 192);
    const double mean = meanRadius(r);
    const std::vector<double> ts = stations(profile, mean, rise, rings);
    Solid solid;
    std::vector<std::vector<int>> outer(at(columns), std::vector<int>(at(rings + 1), -1));
    std::vector<std::vector<int>> inner = outer;
    std::vector<double> apexLevels;
    const int apexOut = static_cast<int>(solid.verts.size());
    solid.verts.push_back({r.centre.x, r.centre.y, base + rise});
    for (int k = 0; k < columns; ++k) {
        const double theta = kTau * k / columns;
        const double rho = radiusAt(r, theta);
        const double ux = std::cos(theta), uy = std::sin(theta);
        Curve curve;
        for (const double t : ts) curve.push_back({t * rho, rise * profile(t)});
        curve.back() = {0.0, rise};
        const Curve deep = offsetCurve(curve, thickness);
        apexLevels.push_back(deep.back().second);
        for (int i = 0; i < rings; ++i) {
            outer[at(k)][at(i)] = static_cast<int>(solid.verts.size());
            solid.verts.push_back({r.centre.x + ux * curve[at(i)].first, r.centre.y + uy * curve[at(i)].first, base + curve[at(i)].second});
        }
        outer[at(k)][at(rings)] = apexOut;
        for (int i = 0; i < rings; ++i) {
            inner[at(k)][at(i)] = static_cast<int>(solid.verts.size());
            solid.verts.push_back({r.centre.x + ux * deep[at(i)].first, r.centre.y + uy * deep[at(i)].first, base + deep[at(i)].second});
        }
    }
    double apexSum = 0.0;
    for (const double level : apexLevels) apexSum += level;
    const int apexIn = static_cast<int>(solid.verts.size());
    solid.verts.push_back({r.centre.x, r.centre.y, base + apexSum / static_cast<double>(apexLevels.size())});
    for (int k = 0; k < columns; ++k) inner[at(k)][at(rings)] = apexIn;
    for (int k = 0; k < columns; ++k) {
        const std::size_t a = at(k);
        const std::size_t n = at((k + 1) % columns);
        for (int i = 0; i < rings; ++i) {
            const std::size_t s = at(i);
            if (i == rings - 1) {
                solid.faces.push_back({{outer[a][s], outer[n][s], apexOut}, Outer});
                solid.faces.push_back({{inner[n][s], inner[a][s], apexIn}, Inner});
            } else {
                solid.faces.push_back({{outer[a][s], outer[n][s], outer[n][s + 1], outer[a][s + 1]}, Outer});
                solid.faces.push_back({{inner[n][s], inner[a][s], inner[a][s + 1], inner[n][s + 1]}, Inner});
            }
        }
        solid.faces.push_back({{outer[a][0], inner[a][0], inner[n][0], outer[n][0]}, Edge});
    }
    return solid;
}

using Unit = std::array<double, 3>;

// The twelve points and twenty faces of an icosahedron with a point straight up.
void icosahedron(std::vector<Unit>& points, std::vector<std::array<int, 3>>& faces)
{
    const double z = 1.0 / std::sqrt(5.0);
    const double r = 2.0 / std::sqrt(5.0);
    points.push_back({0.0, 0.0, 1.0});
    for (int k = 0; k < 5; ++k) points.push_back({r * std::cos(kTau * k / 5), r * std::sin(kTau * k / 5), z});
    for (int k = 0; k < 5; ++k) points.push_back({r * std::cos(kTau * k / 5 + kTau / 10), r * std::sin(kTau * k / 5 + kTau / 10), -z});
    points.push_back({0.0, 0.0, -1.0});
    const int top = 0, upper = 1, lower = 6, bottom = 11;
    for (int k = 0; k < 5; ++k) {
        const int n = (k + 1) % 5;
        faces.push_back({top, upper + k, upper + n});
        faces.push_back({upper + k, lower + k, upper + n});
        faces.push_back({lower + k, lower + n, upper + n});
        faces.push_back({bottom, lower + n, lower + k});
    }
}

// The triangles of the upper half of the icosahedron cut into frequency steps along each edge and pushed out onto the unit
// sphere.
void hemisphere(int frequency, std::vector<Unit>& out, std::vector<std::array<int, 3>>& kept)
{
    std::vector<Unit> points;
    std::vector<std::array<int, 3>> faces;
    icosahedron(points, faces);
    std::map<std::array<long long, 3>, int> index;
    std::vector<Unit> verts;
    const auto point = [&](const Unit& p) {
        const double length = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
        const Unit q{p[0] / length, p[1] / length, p[2] / length};
        const std::array<long long, 3> key{static_cast<long long>(std::nearbyint(q[0] * 1e6)), static_cast<long long>(std::nearbyint(q[1] * 1e6)),
                                           static_cast<long long>(std::nearbyint(q[2] * 1e6))};
        const auto it = index.find(key);
        if (it != index.end()) return it->second;
        index[key] = static_cast<int>(verts.size());
        verts.push_back(q);
        return static_cast<int>(verts.size()) - 1;
    };
    std::vector<std::array<int, 3>> triangles;
    for (const auto& f : faces) {
        const Unit& pa = points[at(f[0])];
        const Unit& pb = points[at(f[1])];
        const Unit& pc = points[at(f[2])];
        std::map<std::pair<int, int>, int> grid;
        for (int i = 0; i <= frequency; ++i) {
            for (int j = 0; j <= frequency - i; ++j) {
                const int k = frequency - i - j;
                Unit p{};
                for (std::size_t m = 0; m < 3; ++m) p[m] = (pa[m] * i + pb[m] * j + pc[m] * k) / frequency;
                grid[{i, j}] = point(p);
            }
        }
        for (int i = 0; i < frequency; ++i) {
            for (int j = 0; j < frequency - i; ++j) {
                triangles.push_back({grid[{i, j}], grid[{i + 1, j}], grid[{i, j + 1}]});
                if (j < frequency - i - 1) triangles.push_back({grid[{i + 1, j}], grid[{i + 1, j + 1}], grid[{i, j + 1}]});
            }
        }
    }
    std::vector<std::array<int, 3>> keep;
    for (const auto& tri : triangles) {
        double lo = 1e300, hi = -1e300;
        for (const int v : tri) {
            lo = std::min(lo, verts[at(v)][2]);
            hi = std::max(hi, verts[at(v)][2]);
        }
        if (!(lo >= -1e-9 && hi > 1e-9)) continue;
        const Unit& a = verts[at(tri[0])];
        const Unit& b = verts[at(tri[1])];
        const Unit& c = verts[at(tri[2])];
        const double nx = (b[1] - a[1]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[1] - a[1]);
        const double ny = (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]);
        const double nz = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
        const double d = nx * (a[0] + b[0] + c[0]) + ny * (a[1] + b[1] + c[1]) + nz * (a[2] + b[2] + c[2]);
        keep.push_back(d > 0 ? tri : std::array<int, 3>{tri[0], tri[2], tri[1]});
    }
    std::set<int> used;
    for (const auto& t : keep) used.insert(t.begin(), t.end());
    std::map<int, int> renumber;
    for (const int v : used) {
        renumber[v] = static_cast<int>(out.size());
        out.push_back(verts[at(v)]);
    }
    for (const auto& t : keep) kept.push_back({renumber[t[0]], renumber[t[1]], renumber[t[2]]});
}

// Maps a point of the unit sphere onto the outline, in from it by inset and lowered by lift at the top.
Vec3 placeOnOutline(const PartShell& r, const Unit& unit, double inset, double lift)
{
    const double t = std::hypot(unit[0], unit[1]);
    const double theta = std::atan2(unit[1], unit[0]);
    const double rho = t > 1e-12 ? std::max(0.0, radiusAt(r, theta) - inset) : 0.0;
    return {r.centre.x + std::cos(theta) * rho * t, r.centre.y + std::sin(theta) * rho * t, r.base + (r.rise - lift) * unit[2]};
}

// The geodesic solid: flat triangles over a half icosahedron, an inner set moved in by the thickness and the rim along the foot.
Solid geodesicSolid(const PartShell& r)
{
    const int frequency = meanRadius(r) < kSmallRadius ? 2 : 4;
    std::vector<Unit> units;
    std::vector<std::array<int, 3>> triangles;
    hemisphere(frequency, units, triangles);
    const double d = r.thickness;
    Solid solid;
    for (const Unit& u : units) solid.verts.push_back(placeOnOutline(r, u, 0.0, 0.0));
    for (const Unit& u : units) solid.verts.push_back(placeOnOutline(r, u, d, d));
    const int count = static_cast<int>(units.size());
    std::map<std::pair<int, int>, int> edges;
    for (const auto& tri : triangles) {
        solid.faces.push_back({{tri[0], tri[1], tri[2]}, Outer});
        solid.faces.push_back({{tri[0] + count, tri[2] + count, tri[1] + count}, Inner});
        ++edges[{tri[0], tri[1]}];
        ++edges[{tri[1], tri[2]}];
        ++edges[{tri[2], tri[0]}];
    }
    for (const auto& entry : edges) {
        const std::pair<int, int> e = entry.first;
        if (edges.count({e.second, e.first}) == 0) solid.faces.push_back({{e.first, e.first + count, e.second + count, e.second}, Edge});
    }
    return solid;
}

// The point of a place on an opening's own frame: lateral u, height v above the sill and w along the direction out of the centre.
Vec3 placeAt(const PartShell& r, const PartShellOpening& o, double u, double v, double w)
{
    return {r.centre.x + o.direction.x * w - o.direction.y * u, r.centre.y + o.direction.y * w + o.direction.x * u, r.base + o.sill + v};
}

// The outline of an opening with its bottom pushed below the floor line when it has no sill.
std::vector<Vec2> cutterOutline(const PartShellOpening& o)
{
    std::vector<Vec2> ring = o.outline;
    if (o.sill < 1e-3) {
        for (Vec2& p : ring) {
            if (p.y < 1e-9) p.y = -kBelow;
        }
    }
    return ring;
}

// A ring moved inward by the same distance on every edge (corners mitred, the mitre kept short).
std::vector<Vec2> insetRing(const std::vector<Vec2>& ring, double distance)
{
    const std::size_t count = ring.size();
    if (count < 3) return ring;
    double area = 0.0;
    for (std::size_t i = 0; i < count; ++i) area += ring[i].x * ring[(i + 1) % count].y - ring[(i + 1) % count].x * ring[i].y;
    const double side = area > 0.0 ? 1.0 : -1.0;
    std::vector<std::optional<Vec2>> normals;
    for (std::size_t i = 0; i < count; ++i) {
        const Vec2 a = ring[i], b = ring[(i + 1) % count];
        const double len = std::hypot(b.x - a.x, b.y - a.y);
        if (len < 1e-9) {
            normals.push_back(std::nullopt);
            continue;
        }
        normals.push_back(Vec2{-(b.y - a.y) / len * side, (b.x - a.x) / len * side});
    }
    std::vector<Vec2> result;
    for (std::size_t i = 0; i < count; ++i) {
        std::optional<Vec2> before, after;
        for (std::size_t k = 1; k <= count && !before; ++k) before = normals[(i + count - k % count) % count];
        for (std::size_t k = 1; k <= count && !after; ++k) after = normals[(i + k - 1) % count];
        if (!before || !after) return ring;
        double mx = before->x + after->x, my = before->y + after->y;
        const double len = std::hypot(mx, my);
        if (len < 1e-9) {
            result.push_back(ring[i]);
            continue;
        }
        mx /= len;
        my /= len;
        const double cosine = std::max(kMitreLimit, mx * after->x + my * after->y);
        result.push_back({ring[i].x + mx * distance / cosine, ring[i].y + my * distance / cosine});
    }
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t j = (i + 1) % count;
        const double before = (ring[j].x - ring[i].x) * (result[j].x - result[i].x) + (ring[j].y - ring[i].y) * (result[j].y - result[i].y);
        if (before <= 0.0) return ring;
    }
    return result;
}

struct Tri {
    std::array<Vec3, 3> p;
};

// The nearest hit of a ray with triangles past minDistance: the distance along the (unit) direction and the triangle, or a
// negative distance.
double rayHit(const std::vector<Tri>& tris, Vec3 origin, Vec3 direction, double minDistance, std::size_t& which)
{
    double best = -1.0;
    for (std::size_t i = 0; i < tris.size(); ++i) {
        const Vec3 e1 = sub(tris[i].p[1], tris[i].p[0]);
        const Vec3 e2 = sub(tris[i].p[2], tris[i].p[0]);
        const Vec3 h = cross(direction, e2);
        const double a = dot(e1, h);
        if (std::fabs(a) < 1e-14) continue;
        const double f = 1.0 / a;
        const Vec3 s = sub(origin, tris[i].p[0]);
        const double u = f * dot(s, h);
        if (u < 0.0 || u > 1.0) continue;
        const Vec3 q = cross(s, e1);
        const double v = f * dot(direction, q);
        if (v < 0.0 || u + v > 1.0) continue;
        const double t = f * dot(e2, q);
        if (t > minDistance && (best < 0.0 || t < best)) {
            best = t;
            which = i;
        }
    }
    return best;
}

// A closed triangle soup as a Manifold, with a face id per triangle, in coordinates relative to origin.
manifold::Manifold toManifold(const std::vector<Vec3>& verts, const std::vector<std::array<int, 3>>& tris,
                              const std::vector<std::uint32_t>& faceIds, Vec3 origin)
{
    manifold::MeshGL mesh;
    mesh.numProp = 3;
    for (const Vec3& v : verts) {
        mesh.vertProperties.push_back(static_cast<float>(v.x - origin.x));
        mesh.vertProperties.push_back(static_cast<float>(v.y - origin.y));
        mesh.vertProperties.push_back(static_cast<float>(v.z - origin.z));
    }
    double volume = 0.0;
    for (const auto& t : tris) {
        const Vec3 a = sub(verts[at(t[0])], origin), b = sub(verts[at(t[1])], origin), c = sub(verts[at(t[2])], origin);
        volume += dot(a, cross(b, c));
    }
    for (const auto& t : tris) {
        mesh.triVerts.push_back(static_cast<std::uint32_t>(t[0]));
        mesh.triVerts.push_back(static_cast<std::uint32_t>(volume < 0.0 ? t[2] : t[1]));
        mesh.triVerts.push_back(static_cast<std::uint32_t>(volume < 0.0 ? t[1] : t[2]));
    }
    mesh.faceID = faceIds;
    return manifold::Manifold(mesh);
}

// The smallest eigenvalue of a symmetric 3 by 3 matrix.
double smallestEigenvalue(const double m[3][3])
{
    const double p1 = m[0][1] * m[0][1] + m[0][2] * m[0][2] + m[1][2] * m[1][2];
    if (p1 < 1e-18) return std::min({m[0][0], m[1][1], m[2][2]});
    const double q = (m[0][0] + m[1][1] + m[2][2]) / 3.0;
    const double p2 = (m[0][0] - q) * (m[0][0] - q) + (m[1][1] - q) * (m[1][1] - q) + (m[2][2] - q) * (m[2][2] - q) + 2.0 * p1;
    const double p = std::sqrt(p2 / 6.0);
    double b[3][3];
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) b[i][j] = (m[i][j] - (i == j ? q : 0.0)) / p;
    }
    const double det = b[0][0] * (b[1][1] * b[2][2] - b[1][2] * b[2][1]) - b[0][1] * (b[1][0] * b[2][2] - b[1][2] * b[2][0]) +
                       b[0][2] * (b[1][0] * b[2][1] - b[1][1] * b[2][0]);
    const double r = std::max(-1.0, std::min(1.0, det / 2.0));
    const double phi = std::acos(r) / 3.0;
    return q + 2.0 * p * std::cos(phi + 2.0 * kPi / 3.0);
}

// True when a point set is thick in all three directions, so a hull can be made of it.
bool hasVolume(const std::vector<Vec3>& points)
{
    Vec3 mean;
    for (const Vec3& p : points) mean = add(mean, p);
    mean = scale(mean, 1.0 / static_cast<double>(points.size()));
    double m[3][3] = {};
    for (const Vec3& p : points) {
        const double d[3] = {p.x - mean.x, p.y - mean.y, p.z - mean.z};
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) m[i][j] += d[i] * d[j];
        }
    }
    const double smallest = std::sqrt(std::max(0.0, smallestEigenvalue(m)));
    return smallest / std::sqrt(static_cast<double>(points.size())) > kMinSpread;
}

// At most kMaxHullPoints points, the ones farthest along a fixed set of directions.
std::vector<Vec3> thinOut(const std::vector<Vec3>& points)
{
    if (points.size() <= kMaxHullPoints) return points;
    std::set<std::size_t> keep;
    const int steps = 8;
    for (int a = 0; a < steps; ++a) {
        for (int b = 1; b < steps; ++b) {
            const double phi = kPi * b / steps, theta = kTau * a / steps;
            const Vec3 d{std::sin(phi) * std::cos(theta), std::sin(phi) * std::sin(theta), std::cos(phi)};
            std::size_t best = 0;
            double bestValue = -1e300;
            for (std::size_t i = 0; i < points.size(); ++i) {
                const double v = dot(points[i], d);
                if (v > bestValue) {
                    bestValue = v;
                    best = i;
                }
            }
            keep.insert(best);
        }
    }
    std::vector<Vec3> out;
    for (const std::size_t i : keep) out.push_back(points[i]);
    return out;
}

// Which side of an opening a point lies on: 0 away from it, 1 left, 2 right, 3 above, 4 below.
int sideOf(const PartShell& r, const PartShellOpening& o, Vec3 p)
{
    const double ox = p.x - r.centre.x, oy = p.y - r.centre.y;
    const double along = ox * o.direction.x + oy * o.direction.y;
    if (along <= 0.0) return 0;
    const double lateral = -ox * o.direction.y + oy * o.direction.x;
    const double half = o.width * 0.5;
    if (lateral < -half) return 1;
    if (lateral > half) return 2;
    if (p.z - r.base > o.sill + o.height) return 3;
    return 4;
}

using Key = std::array<long long, 3>;

Key placeKey(Vec3 p) { return {std::llround(p.x * 1e5), std::llround(p.y * 1e5), std::llround(p.z * 1e5)}; }

// The triangles of one face of the made shell and the role it has.
struct Piece {
    std::vector<std::array<Vec3, 3>> tris;
    int role = Outer;
};

Vec3 centreOf(const Piece& piece)
{
    std::set<Key> seen;
    Vec3 sum;
    int n = 0;
    for (const auto& t : piece.tris) {
        for (const Vec3& p : t) {
            if (seen.insert(placeKey(p)).second) {
                sum = add(sum, p);
                ++n;
            }
        }
    }
    return n ? scale(sum, 1.0 / n) : Vec3{};
}

Vec3 normalOf(const Piece& piece)
{
    Vec3 n;
    for (const auto& t : piece.tris) n = add(n, cross(sub(t[1], t[0]), sub(t[2], t[0])));
    return normalized(n);
}

}

// Builds the shell of a part.
bool buildShellMesh(const BuildPart& part, ShellMesh& out, std::string& why)
{
    const PartShell& r = *part.shell;
    Profile profile = domeProfile;
    Solid solid;
    bool polar = true;
    if (r.type == "dome") {
        solid = revolvedSolid(r, domeProfile, 16);
    } else if (r.type == "cone") {
        profile = coneProfile;
        solid = revolvedSolid(r, coneProfile, 6);
    } else if (r.type == "geodesic") {
        polar = false;
        solid = geodesicSolid(r);
    } else {
        why = "there is no shell type " + r.type;
        return false;
    }

    // The solid as triangles, each with the id of the face it came from, turned to face outward.
    std::vector<std::array<int, 3>> tris;
    std::vector<std::uint32_t> ids;
    for (std::size_t f = 0; f < solid.faces.size(); ++f) {
        const std::vector<int>& idx = solid.faces[f].indices;
        for (std::size_t k = 1; k + 1 < idx.size(); ++k) {
            tris.push_back({idx[0], idx[k], idx[k + 1]});
            ids.push_back(static_cast<std::uint32_t>(f));
        }
    }
    double volume = 0.0;
    for (const auto& t : tris) volume += dot(solid.verts[at(t[0])], cross(solid.verts[at(t[1])], solid.verts[at(t[2])]));
    if (volume < 0.0) {
        for (auto& t : tris) std::swap(t[1], t[2]);
    }
    std::vector<Tri> solidTris;
    for (const auto& t : tris) solidTris.push_back({{solid.verts[at(t[0])], solid.verts[at(t[1])], solid.verts[at(t[2])]}});

    // The reach of a cutter and the middle of each window's pane, found on the uncut solid.
    double reach = 0.0;
    for (int k = 0; k < 72; ++k) reach = std::max(reach, radiusAt(r, kTau * k / 72));
    reach = reach * 2.0 + 2.0;
    struct Pane {
        std::size_t opening;
        Vec3 middle;
        Vec3 normal;
    };
    std::vector<Pane> panes;
    for (std::size_t o = 0; o < r.openings.size(); ++o) {
        const PartShellOpening& op = r.openings[o];
        if (op.kind != "window") continue;
        const Vec3 start = placeAt(r, op, 0.0, op.height * 0.5, reach);
        const Vec3 heading = normalized(sub(placeAt(r, op, 0.0, op.height * 0.5, reach - 1.0), start));
        std::size_t which = 0;
        const double first = rayHit(solidTris, start, heading, 0.0, which);
        if (first < 0.0) continue;
        const Vec3 hit = add(start, scale(heading, first));
        const Vec3 normal = normalized(cross(sub(solidTris[which].p[1], solidTris[which].p[0]), sub(solidTris[which].p[2], solidTris[which].p[0])));
        std::size_t other = 0;
        const Vec3 from = add(hit, scale(heading, 1e-4));
        const double second = rayHit(solidTris, from, heading, 0.0, other);
        if (second < 0.0) continue;
        panes.push_back({o, scale(add(hit, add(from, scale(heading, second))), 0.5), normal});
    }

    // Cut every opening through the solid. The made triangles are grouped by the face they came from.
    std::vector<Piece> pieces;
    const Vec3 origin{r.centre.x, r.centre.y, r.base};
    const auto uncut = [&]() {
        pieces.assign(solid.faces.size(), Piece{});
        for (std::size_t t = 0; t < tris.size(); ++t) {
            pieces[ids[t]].tris.push_back({solid.verts[at(tris[t][0])], solid.verts[at(tris[t][1])], solid.verts[at(tris[t][2])]});
        }
    };
    if (r.openings.empty()) {
        uncut();
    } else {
        manifold::Manifold result = toManifold(solid.verts, tris, ids, origin);
        bool ok = result.Status() == manifold::Manifold::Error::NoError;
        std::uint32_t nextId = static_cast<std::uint32_t>(solid.faces.size());
        for (std::size_t o = 0; o < r.openings.size() && ok; ++o) {
            const PartShellOpening& op = r.openings[o];
            const std::vector<Vec2> ring = cutterOutline(op);
            std::vector<Vec3> verts;
            for (const Vec2& p : ring) verts.push_back(placeAt(r, op, p.x, p.y, 0.0));
            for (const Vec2& p : ring) verts.push_back(placeAt(r, op, p.x, p.y, reach));
            const int n = static_cast<int>(ring.size());
            std::vector<std::array<int, 3>> ct;
            for (const auto& t : triangulate(ring, {})) {
                ct.push_back({n + t[0], n + t[1], n + t[2]});
                ct.push_back({t[0], t[2], t[1]});
            }
            for (int i = 0; i < n; ++i) {
                const int j = (i + 1) % n;
                ct.push_back({i, j, n + j});
                ct.push_back({i, n + j, n + i});
            }
            std::vector<std::uint32_t> cid;
            for (std::size_t i = 0; i < ct.size(); ++i) cid.push_back(nextId++);
            const manifold::Manifold cutter = toManifold(verts, ct, cid, origin);
            if (cutter.Status() != manifold::Manifold::Error::NoError) {
                ok = false;
                break;
            }
            result = result - cutter;
            ok = result.Status() == manifold::Manifold::Error::NoError;
        }
        if (!ok) {
            out.warnings.push_back({"shell_not_closed", "The openings of " + part.object + " could not be cut, so the shell is built without them."});
            uncut();
        } else {
            const manifold::MeshGL g = result.GetMeshGL();
            const std::size_t props = static_cast<std::size_t>(g.numProp);
            const auto vertex = [&](std::uint32_t i) {
                return Vec3{g.vertProperties[i * props] + origin.x, g.vertProperties[i * props + 1] + origin.y, g.vertProperties[i * props + 2] + origin.z};
            };
            std::map<std::uint32_t, std::size_t> piece;
            for (std::size_t t = 0; t + 2 < g.triVerts.size(); t += 3) {
                const std::uint32_t id = t / 3 < g.faceID.size() ? g.faceID[t / 3] : static_cast<std::uint32_t>(solid.faces.size());
                const auto [it, added] = piece.try_emplace(id, pieces.size());
                if (added) {
                    Piece p;
                    p.role = id >= solid.faces.size() ? static_cast<int>(Frame) : static_cast<int>(Outer);
                    pieces.push_back(std::move(p));
                }
                pieces[it->second].tris.push_back({vertex(g.triVerts[t]), vertex(g.triVerts[t + 1]), vertex(g.triVerts[t + 2])});
            }
        }
    }

    // The role of every face from where it is: the flat bottom is the rim, the rest of the solid's faces are the outer surface
    // when they look away from the hollow inside and the inner surface otherwise.
    const Vec3 inside{r.centre.x, r.centre.y, r.base + 0.05};
    for (Piece& piece : pieces) {
        if (piece.tris.empty() || piece.role == Frame) continue;
        const Vec3 n = normalOf(piece);
        bool flat = n.z < -0.99;
        for (const auto& t : piece.tris) {
            for (const Vec3& p : t) flat = flat && std::fabs(p.z - r.base) < 1e-4;
        }
        if (flat) piece.role = Edge;
        else piece.role = dot(n, sub(centreOf(piece), inside)) > 0.0 ? Outer : Inner;
    }

    // Glass panes of the windows.
    for (const Pane& pane : panes) {
        const PartShellOpening& op = r.openings[pane.opening];
        const Vec3 origin0 = placeAt(r, op, 0, 0, 0);
        const Vec3 direction = sub(placeAt(r, op, 0, 0, 1), origin0);
        Vec3 normal = normalized(pane.normal);
        if (dot(normal, direction) < 0.0) normal = scale(normal, -1.0);
        const std::vector<Vec2> ring = insetRing(op.outline, kGap);
        std::vector<Vec3> points;
        for (const Vec2& p : ring) {
            const Vec3 start = placeAt(r, op, p.x, p.y, 0.0);
            double slant = dot(direction, normal);
            if (std::fabs(slant) < kMinSlant) slant = std::copysign(kMinSlant, slant != 0.0 ? slant : 1.0);
            double along = dot(sub(pane.middle, start), normal) / slant;
            along = std::max(-kMaxAlong, std::min(kMaxAlong, along));
            points.push_back(add(start, scale(direction, along)));
        }
        const int n = static_cast<int>(ring.size());
        std::vector<Vec3> verts;
        for (const Vec3& p : points) verts.push_back(add(p, scale(normal, kPane * 0.5)));
        for (const Vec3& p : points) verts.push_back(sub(p, scale(normal, kPane * 0.5)));
        std::vector<std::array<int, 3>> gt;
        for (const auto& t : triangulate(ring, {})) {
            gt.push_back({t[0], t[1], t[2]});
            gt.push_back({n + t[0], n + t[2], n + t[1]});
        }
        for (int i = 0; i < n; ++i) {
            const int j = (i + 1) % n;
            gt.push_back({n + i, n + j, j});
            gt.push_back({n + i, j, i});
        }
        double slab = 0.0;
        for (const auto& t : gt) slab += dot(verts[at(t[0])], cross(verts[at(t[1])], verts[at(t[2])]));
        Piece piece;
        piece.role = Glass;
        for (const auto& t : gt) {
            piece.tris.push_back({verts[at(t[0])], verts[at(slab < 0.0 ? t[2] : t[1])], verts[at(slab < 0.0 ? t[1] : t[2])]});
        }
        pieces.push_back(std::move(piece));
    }

    // UVs in metres and the mesh.
    const std::array<const std::string*, 5> names = {&r.slotSet.outer, &r.slotSet.inner, &r.slotSet.edge,
                                                     r.slotSet.frame.empty() ? &r.slotSet.edge : &r.slotSet.frame,
                                                     r.slotSet.glass.empty() ? &r.slotSet.edge : &r.slotSet.glass};
    const double mean = meanRadius(r);
    const Locator locator(profile, mean, r.rise);
    std::map<Key, double> heights;
    MeshBuilder builder;
    for (int role = 0; role < 5; ++role) {
        const std::string& slot = *names[at(role)];
        for (const Piece& piece : pieces) {
            if (piece.role != role || piece.tris.empty()) continue;
            std::vector<Vec3> points;
            std::vector<Vec2> uvs;
            const Vec3 centre = centreOf(piece);
            const Vec3 pieceNormal = normalOf(piece);
            const bool surface = role == Outer || role == Inner;
            double across = 0.0;
            double look = 0.0;
            if (surface && polar) {
                look = std::atan2(centre.y - r.centre.y, centre.x - r.centre.x);
                std::set<Key> seen;
                double sum = 0.0;
                int n = 0;
                for (const auto& t : piece.tris) {
                    for (const Vec3& p : t) {
                        if (seen.insert(placeKey(p)).second) {
                            sum += std::hypot(p.x - r.centre.x, p.y - r.centre.y);
                            ++n;
                        }
                    }
                }
                across = std::max(n ? sum / n : 0.0, 1e-3);
            }
            Vec3 acrossAxis = cross(Vec3{0, 0, 1}, pieceNormal);
            if (length(acrossAxis) < 1e-6) acrossAxis = {1, 0, 0};
            acrossAxis = normalized(acrossAxis);
            const Vec3 slope = cross(pieceNormal, acrossAxis);
            for (const auto& t : piece.tris) {
                const Vec3 triNormal = normalized(cross(sub(t[1], t[0]), sub(t[2], t[0])));
                for (const Vec3& p : t) {
                    points.push_back(p);
                    if (surface && polar) {
                        const double dx = p.x - r.centre.x, dy = p.y - r.centre.y;
                        const double rr = std::hypot(dx, dy);
                        double theta = std::atan2(dy, dx);
                        theta += kTau * std::nearbyint((look - theta) / kTau);
                        const double rho = radiusAt(r, theta);
                        const Key key = placeKey(p);
                        auto it = heights.find(key);
                        if (it == heights.end()) {
                            const double x = rho > 1e-9 ? std::min(1.0, rr / rho) * mean : 0.0;
                            it = heights.emplace(key, locator.locate(x, p.z - r.base)).first;
                        }
                        const double u = theta * across;
                        uvs.push_back({role == Inner ? -u : u, it->second});
                    } else if (surface) {
                        const double u = dot(p, acrossAxis);
                        uvs.push_back({role == Inner ? -u : u, dot(p, slope)});
                    } else {
                        uvs.push_back(projectedUv(p, triNormal));
                    }
                }
            }
            builder.addTrianglesUv(points, uvs, slot);
        }
    }
    out.mesh = builder.take(part.object);
    if (polar) {
        std::vector<bool> smooth(out.mesh.indices.size() / 3, false);
        for (const NativeSubmesh& s : out.mesh.submeshes) {
            if (s.slot != r.slotSet.outer && s.slot != r.slotSet.inner) continue;
            for (std::uint32_t i = s.firstIndex; i < s.firstIndex + s.indexCount; i += 3) smooth[i / 3] = true;
        }
        nativeweld::smoothNormals(out.mesh, [&](std::size_t t) { return smooth[t]; }, kSmoothAngle);
    }

    // Collision: the points of faces grouped by sector, height band and side of each opening, one hull each.
    const int sectors = std::max(8, std::min(kMaxSectors, static_cast<int>(std::nearbyint(kTau * mean / kCell))));
    const int bands = std::max(2, std::min(kMaxBands, static_cast<int>(std::nearbyint(r.rise / kCell))));
    std::map<std::vector<int>, std::map<Key, Vec3>> groups;
    for (const Piece& piece : pieces) {
        for (const auto& t : piece.tris) {
            const Vec3 c = scale(add(add(t[0], t[1]), t[2]), 1.0 / 3.0);
            double theta = std::fmod(std::atan2(c.y - r.centre.y, c.x - r.centre.x), kTau);
            if (theta < 0.0) theta += kTau;
            const int sector = std::min(sectors - 1, static_cast<int>(theta / kTau * sectors));
            const int band = std::min(bands - 1, std::max(0, static_cast<int>((c.z - r.base) / r.rise * bands)));
            std::vector<int> key{sector, band};
            for (const PartShellOpening& op : r.openings) key.push_back(sideOf(r, op, c));
            auto& set = groups[key];
            for (const Vec3& p : t) {
                const Vec3 rounded{std::round(p.x * 1e5) / 1e5, std::round(p.y * 1e5) / 1e5, std::round(p.z * 1e5) / 1e5};
                set.emplace(placeKey(rounded), rounded);
            }
        }
    }
    for (const auto& entry : groups) {
        std::vector<Vec3> points;
        for (const auto& p : entry.second) points.push_back(p.second);
        if (points.size() < 4 || !hasVolume(points)) continue;
        out.hulls.push_back(thinOut(points));
    }
    return true;
}

}

#include "Zones.h"

#include "FarBake.h"
#include "MeshCut.h"

#include "Sha1.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <tuple>

namespace plynth::nativezone {

namespace {

bool blocks(const std::string& kind)
{
    return kind == "walls" || kind == "floor" || kind == "ceiling" || kind == "slab" || kind == "roof" || kind == "stair" ||
           kind == "door" || kind == "window";
}

bool bothSides(const std::string& kind)
{
    return kind == "floor" || kind == "ceiling";
}

bool takesPart(const NativeScene& scene, const NativeInstance& inst)
{
    return inst.mesh < scene.meshes.size() && inst.kind != "kit" && inst.group != "far" && inst.group != "exterior";
}

double determinantOf(const NativeMatrix& m)
{
    return m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]);
}

struct World {
    std::array<double, 3> p[3];
};

std::array<double, 3> toArray(Float3 f)
{
    return {f.x, f.y, f.z};
}

// The triangles of an instance in the world, turned so each looks the way its mesh says.
std::vector<World> worldTriangles(const NativeScene& scene, const NativeInstance& inst)
{
    const NativeMesh& mesh = scene.meshes[inst.mesh];
    const bool flip = determinantOf(inst.transform) < 0.0;
    std::vector<World> out;
    out.reserve(mesh.indices.size() / 3);
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        World w;
        for (int c = 0; c < 3; ++c) w.p[c] = toArray(nativecut::moved(inst.transform, mesh.positions[mesh.indices[i + static_cast<std::size_t>(c)]]));
        if (flip) std::swap(w.p[1], w.p[2]);
        out.push_back(w);
    }
    return out;
}

nativefar::SourceTri sourceOf(const World& w, bool reversed)
{
    nativefar::SourceTri t;
    const int order[3] = {0, reversed ? 2 : 1, reversed ? 1 : 2};
    for (int c = 0; c < 3; ++c) {
        const auto& p = w.p[order[c]];
        t.p[c] = Float3{static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
    }
    return t;
}

// The faces that cut an opening through a wall (the jambs, the head and the sill) are outside faces even though they look
// across the opening: a face that cannot be seen from outside, shares an edge with one that can and stands square to it,
// and the faces in its own plane that touch it. A wall top next to an inside face does not count (the top is not a reveal).
void markReveals(const NativeMesh& mesh, std::vector<char>& outside)
{
    using Key = std::tuple<long long, long long, long long>;
    const std::size_t count = mesh.indices.size() / 3;
    if (count == 0) return;
    const auto keyOf = [&](std::uint32_t index) {
        const Float3 p = mesh.positions[index];
        return Key{std::llround(p.x * 10000.0), std::llround(p.y * 10000.0), std::llround(p.z * 10000.0)};
    };
    std::vector<std::array<double, 3>> normal(count);
    std::map<std::pair<Key, Key>, std::vector<std::size_t>> edges;
    for (std::size_t t = 0; t < count; ++t) {
        const Float3 a = mesh.positions[mesh.indices[t * 3]];
        const Float3 b = mesh.positions[mesh.indices[t * 3 + 1]];
        const Float3 c = mesh.positions[mesh.indices[t * 3 + 2]];
        const double ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
        const double vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
        std::array<double, 3> n{uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx};
        const double length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (length > 1e-12) n = {n[0] / length, n[1] / length, n[2] / length};
        normal[t] = n;
        for (int e = 0; e < 3; ++e) {
            Key k0 = keyOf(mesh.indices[t * 3 + static_cast<std::size_t>(e)]);
            Key k1 = keyOf(mesh.indices[t * 3 + static_cast<std::size_t>((e + 1) % 3)]);
            if (k1 < k0) std::swap(k0, k1);
            edges[{k0, k1}].push_back(t);
        }
    }
    const auto dot = [](const std::array<double, 3>& a, const std::array<double, 3>& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const auto neighbours = [&](std::size_t t) {
        std::vector<std::size_t> found;
        for (int e = 0; e < 3; ++e) {
            Key k0 = keyOf(mesh.indices[t * 3 + static_cast<std::size_t>(e)]);
            Key k1 = keyOf(mesh.indices[t * 3 + static_cast<std::size_t>((e + 1) % 3)]);
            if (k1 < k0) std::swap(k0, k1);
            for (const std::size_t other : edges[{k0, k1}]) {
                if (other != t) found.push_back(other);
            }
        }
        return found;
    };
    std::vector<std::size_t> grow;
    std::vector<char> reveal(count, 0);
    for (std::size_t t = 0; t < count; ++t) {
        if (outside[t]) continue;
        const bool upright = std::fabs(normal[t][2]) < 0.5;
        for (const std::size_t u : neighbours(t)) {
            if (!outside[u] || std::fabs(dot(normal[t], normal[u])) > 0.5) continue;
            if (upright && std::fabs(normal[u][2]) >= 0.5) continue;
            reveal[t] = 1;
            grow.push_back(t);
            break;
        }
    }
    for (std::size_t k = 0; k < grow.size(); ++k) {
        const std::size_t t = grow[k];
        for (const std::size_t u : neighbours(t)) {
            if (outside[u] || reveal[u] || dot(normal[t], normal[u]) < 0.99) continue;
            reveal[u] = 1;
            grow.push_back(u);
        }
    }
    for (std::size_t t = 0; t < count; ++t) {
        if (reveal[t]) outside[t] = 1;
    }
}

}

// Says which kinds hide what is behind them.
bool blocksView(const std::string& kind)
{
    return blocks(kind);
}

// The material of the back planes: dark and rough, left free for a fake interior to take over.
NativeMaterial backMaterial()
{
    NativeMaterial m;
    m.key = std::string(kBackSlot);
    m.slot = m.key;
    m.baseColour = {0.03f, 0.03f, 0.035f, 1.0f};
    m.roughness = 0.9f;
    m.metallic = 0.0f;
    m.tileSize = 1.0;
    Sha1 sha;
    sha.add(m.key);
    sha.add(m.baseColour.data(), sizeof(float) * 4);
    sha.add(&m.roughness, sizeof(float));
    m.hash = sha.finish();
    return m;
}

// Sorts every face of the scene.
Zones classifyZones(const NativeScene& scene)
{
    Zones out;
    out.instances.resize(scene.instances.size());
    std::vector<nativefar::SourceTri> all;
    struct Owner {
        std::size_t instance;
        std::size_t triangle;
        bool reversed;
    };
    std::vector<Owner> owners;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const NativeInstance& inst = scene.instances[i];
        if (!takesPart(scene, inst)) continue;
        out.instances[i].sorted = true;
        if (!blocks(inst.kind)) continue;
        const std::vector<World> triangles = worldTriangles(scene, inst);
        for (std::size_t t = 0; t < triangles.size(); ++t) {
            all.push_back(sourceOf(triangles[t], false));
            owners.push_back({i, t, false});
            if (bothSides(inst.kind)) {
                all.push_back(sourceOf(triangles[t], true));
                owners.push_back({i, t, true});
            }
        }
    }
    const std::vector<char> seen = nativefar::visibleFromOutside(all);
    std::vector<std::vector<char>> outside(scene.instances.size());
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        if (out.instances[i].sorted) outside[i].assign(scene.meshes[scene.instances[i].mesh].indices.size() / 3, 0);
    }
    for (std::size_t k = 0; k < owners.size(); ++k) {
        if (seen[k]) outside[owners[k].instance][owners[k].triangle] = 1;
    }
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        InstanceZone& zone = out.instances[i];
        if (!zone.sorted) continue;
        const NativeInstance& inst = scene.instances[i];
        const std::size_t count = outside[i].size();
        zone.inside.assign(count, 0);
        if (inst.kind == "item" || inst.kind == "dressing") {
            zone.inside.assign(count, 1);
        } else if (inst.kind == "door" || inst.kind == "window") {
            const bool seenFromOutside = std::any_of(outside[i].begin(), outside[i].end(), [](char c) { return c != 0; });
            zone.inside.assign(count, seenFromOutside ? 0 : 1);
            if (!seenFromOutside && !inst.id.empty()) out.insideOpenings.push_back(inst.id);
        } else if (blocks(inst.kind)) {
            if (inst.kind == "walls") markReveals(scene.meshes[inst.mesh], outside[i]);
            for (std::size_t t = 0; t < count; ++t) zone.inside[t] = outside[i][t] ? 0 : 1;
        }
        for (const char c : zone.inside) (c ? zone.insideTriangles : zone.outsideTriangles) += 1;
    }
    std::sort(out.insideOpenings.begin(), out.insideOpenings.end());
    out.insideOpenings.erase(std::unique(out.insideOpenings.begin(), out.insideOpenings.end()), out.insideOpenings.end());
    return out;
}

// The horizontal direction a tunnel runs along.
bool tunnelAxis(const std::vector<std::array<double, 3>>& normals, std::array<double, 2>& axis)
{
    double sxx = 0.0;
    double sxy = 0.0;
    double syy = 0.0;
    for (const auto& n : normals) {
        sxx += n[0] * n[0];
        sxy += n[0] * n[1];
        syy += n[1] * n[1];
    }
    if (sxx + syy < 1e-9) return false;
    const double trace = sxx + syy;
    const double determinant = sxx * syy - sxy * sxy;
    const double half = trace * trace / 4.0;
    const double smallest = trace / 2.0 - (half > determinant ? std::sqrt(half - determinant) : 0.0);
    double vx = 0.0;
    double vy = 0.0;
    if (std::fabs(sxy) > 1e-12) {
        vx = smallest - syy;
        vy = sxy;
    } else if (sxx <= syy) {
        vx = 1.0;
    } else {
        vy = 1.0;
    }
    const double length = std::sqrt(vx * vx + vy * vy);
    if (length < 1e-12) return false;
    axis = {vx / length, vy / length};
    return true;
}

// The plane at the mean depth of the points, spanning their sideways and vertical range.
BackPlane backPlaneOf(const std::vector<std::array<double, 3>>& points, std::array<double, 2> outward)
{
    const double length = std::sqrt(outward[0] * outward[0] + outward[1] * outward[1]);
    const double ax = outward[0] / length;
    const double ay = outward[1] / length;
    const double tx = -ay;
    const double ty = ax;
    double depth = 0.0;
    double low = 1e300;
    double high = -1e300;
    double bottom = 1e300;
    double top = -1e300;
    for (const auto& p : points) {
        depth += p[0] * ax + p[1] * ay;
        const double across = p[0] * tx + p[1] * ty;
        low = std::min(low, across);
        high = std::max(high, across);
        bottom = std::min(bottom, p[2]);
        top = std::max(top, p[2]);
    }
    depth /= static_cast<double>(points.size());
    const auto corner = [&](double u, double z) {
        return Float3{static_cast<float>(depth * ax + u * tx), static_cast<float>(depth * ay + u * ty), static_cast<float>(z)};
    };
    BackPlane plane;
    plane.corner = {corner(low, bottom), corner(high, bottom), corner(high, top), corner(low, top)};
    plane.normal = Float3{static_cast<float>(ax), static_cast<float>(ay), 0.0f};
    return plane;
}

// The back planes of the openings in outside walls.
std::vector<BackPlane> closeOpenings(const NativeScene& scene, const Zones& zones, const std::vector<std::array<Float3, 3>>& gone)
{
    using Key = std::tuple<long long, long long, long long>;
    const auto keyOf = [](const std::array<double, 3>& p) {
        return Key{std::llround(p[0] * 10000.0), std::llround(p[1] * 10000.0), std::llround(p[2] * 10000.0)};
    };
    struct Wall {
        std::array<std::array<double, 3>, 3> p;
    };
    std::vector<Wall> walls;
    std::map<std::pair<Key, Key>, int> edges;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const NativeInstance& inst = scene.instances[i];
        if (inst.kind != "walls" || !zones.instances[i].sorted) continue;
        const std::vector<World> triangles = worldTriangles(scene, inst);
        for (std::size_t t = 0; t < triangles.size(); ++t) {
            if (zones.instances[i].inside[t]) continue;
            Wall w{{triangles[t].p[0], triangles[t].p[1], triangles[t].p[2]}};
            for (int c = 0; c < 3; ++c) {
                Key a = keyOf(w.p[static_cast<std::size_t>(c)]);
                Key b = keyOf(w.p[static_cast<std::size_t>((c + 1) % 3)]);
                if (b < a) std::swap(a, b);
                edges[{a, b}] += 1;
            }
            walls.push_back(w);
        }
    }
    for (const std::array<Float3, 3>& triangle : gone) {
        for (std::size_t c = 0; c < 3; ++c) {
            Key a = keyOf(toArray(triangle[c]));
            Key b = keyOf(toArray(triangle[(c + 1) % 3]));
            if (b < a) std::swap(a, b);
            edges[{a, b}] += 1;
        }
    }
    std::vector<BackPlane> planes;
    constexpr double kReach = 0.3;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const NativeInstance& inst = scene.instances[i];
        if ((inst.kind != "door" && inst.kind != "window") || !zones.instances[i].sorted || zones.instances[i].allInside()) continue;
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        std::array<double, 3> low{1e300, 1e300, 1e300};
        std::array<double, 3> high{-1e300, -1e300, -1e300};
        for (int corner = 0; corner < 8; ++corner) {
            const Float3 c{(corner & 1) ? mesh.boundsMax.x : mesh.boundsMin.x, (corner & 2) ? mesh.boundsMax.y : mesh.boundsMin.y,
                           (corner & 4) ? mesh.boundsMax.z : mesh.boundsMin.z};
            const Float3 w = nativecut::moved(inst.transform, c);
            const std::array<double, 3> p = toArray(w);
            for (std::size_t a = 0; a < 3; ++a) {
                low[a] = std::min(low[a], p[a] - kReach);
                high[a] = std::max(high[a], p[a] + kReach);
            }
        }
        const auto inBox = [&](const std::array<double, 3>& p) {
            for (std::size_t a = 0; a < 3; ++a) {
                if (p[a] < low[a] || p[a] > high[a]) return false;
            }
            return true;
        };
        // The faces of the tunnel that have an open edge: their normals give the way the tunnel runs, their corners the depth.
        std::vector<std::array<double, 3>> normals;
        std::vector<std::array<double, 3>> every;
        std::vector<std::array<double, 3>> open;
        std::set<Key> seen;
        for (const Wall& w : walls) {
            if (!inBox(w.p[0]) || !inBox(w.p[1]) || !inBox(w.p[2])) continue;
            bool hasOpenEdge = false;
            for (int c = 0; c < 3; ++c) {
                const auto& a = w.p[static_cast<std::size_t>(c)];
                const auto& b = w.p[static_cast<std::size_t>((c + 1) % 3)];
                Key ka = keyOf(a);
                Key kb = keyOf(b);
                if (kb < ka) std::swap(ka, kb);
                if (edges[{ka, kb}] != 1) continue;
                hasOpenEdge = true;
                if (seen.insert(keyOf(a)).second) open.push_back(a);
                if (seen.insert(keyOf(b)).second) open.push_back(b);
            }
            if (!hasOpenEdge) continue;
            const std::array<double, 3> u{w.p[1][0] - w.p[0][0], w.p[1][1] - w.p[0][1], w.p[1][2] - w.p[0][2]};
            const std::array<double, 3> v{w.p[2][0] - w.p[0][0], w.p[2][1] - w.p[0][1], w.p[2][2] - w.p[0][2]};
            const std::array<double, 3> n{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
            const double length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (length < 1e-12) continue;
            normals.push_back({n[0] / length, n[1] / length, n[2] / length});
            for (const auto& corner : w.p) every.push_back(corner);
        }
        std::array<double, 2> axis{};
        if (open.size() < 3 || !tunnelAxis(normals, axis)) continue;
        double depthOpen = 0.0;
        for (const auto& p : open) depthOpen += p[0] * axis[0] + p[1] * axis[1];
        depthOpen /= static_cast<double>(open.size());
        double depthAll = 0.0;
        for (const auto& p : every) depthAll += p[0] * axis[0] + p[1] * axis[1];
        depthAll /= static_cast<double>(every.size());
        const std::array<double, 2> outward = depthOpen < depthAll ? axis : std::array<double, 2>{-axis[0], -axis[1]};
        const BackPlane plane = backPlaneOf(open, outward);
        const auto side = [](Float3 a, Float3 b) {
            return std::sqrt(static_cast<double>((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y) + (b.z - a.z) * (b.z - a.z)));
        };
        const double width = side(plane.corner[0], plane.corner[1]);
        const double height = side(plane.corner[0], plane.corner[3]);
        if (width * height > kMaxPlaneArea || width < 1e-4 || height < 1e-4) continue;
        planes.push_back(plane);
    }
    return planes;
}

}

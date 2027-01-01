#include "plynth/core/native/MeshBuilder.h"

#include "NativeGeometry.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace plynth {

using namespace nativegeo;

namespace {

Float3 toFloat(Vec3 p) { return {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)}; }

}

// Finds or makes the triangle list of a slot. Slots keep the order of first use.
MeshBuilder::Slot& MeshBuilder::slot(std::string_view name)
{
    for (Slot& s : slots_) {
        if (s.name == name) return s;
    }
    slots_.push_back({std::string(name), {}, {}});
    return slots_.back();
}

// Adds one planar polygon with holes.
void MeshBuilder::addFace(const std::vector<Vec3>& outlineIn, const std::vector<std::vector<Vec3>>& holesIn, std::string_view slotName)
{
    const std::vector<Vec3> outline = cleanRing(outlineIn);
    if (outline.size() < 3) return;
    std::vector<std::vector<Vec3>> holes;
    for (const std::vector<Vec3>& hole : holesIn) {
        std::vector<Vec3> clean = cleanRing(hole);
        if (clean.size() >= 3) holes.push_back(std::move(clean));
    }
    const Vec3 normal = normalized(newellNormal(outline));
    if (length(normal) < 0.5) return;
    std::vector<Vec3> points = outline;
    for (const auto& hole : holes) points.insert(points.end(), hole.begin(), hole.end());
    Slot& s = slot(slotName);
    const bool uvs = !s.uvs.empty();
    for (const std::array<int, 3>& t : triangulate(outline, holes, normal)) {
        for (int k = 0; k < 3; ++k) {
            s.points.push_back(points[static_cast<std::size_t>(t[static_cast<std::size_t>(k)])]);
            if (uvs) s.uvs.push_back({std::nan(""), std::nan("")});
        }
    }
}

// Adds a solid raised from bottom to top.
void MeshBuilder::addPrism(const std::vector<Vec2>& outlineIn, const std::vector<std::vector<Vec2>>& holesIn, double bottom, double top,
                           std::string_view slotName, std::string_view sideSlot)
{
    std::vector<Vec2> outline = cleanRing(outlineIn);
    if (outline.size() < 3 || !(top - bottom > 1e-9) || std::fabs(ringArea(outline)) < 1e-9) return;
    if (ringArea(outline) < 0.0) std::reverse(outline.begin(), outline.end());
    std::vector<std::vector<Vec2>> holes;
    for (const std::vector<Vec2>& hole : holesIn) {
        std::vector<Vec2> clean = cleanRing(hole);
        if (clean.size() < 3) continue;
        if (ringArea(clean) > 0.0) std::reverse(clean.begin(), clean.end());
        holes.push_back(std::move(clean));
    }
    std::vector<Vec2> flat = outline;
    for (const auto& hole : holes) flat.insert(flat.end(), hole.begin(), hole.end());
    Slot& cap = slot(slotName);
    const auto place = [&](const Vec2& p, double z) { return Vec3{p.x, p.y, z}; };
    for (const std::array<int, 3>& t : triangulate(outline, holes)) {
        const Vec2 a = flat[static_cast<std::size_t>(t[0])];
        const Vec2 b = flat[static_cast<std::size_t>(t[1])];
        const Vec2 c = flat[static_cast<std::size_t>(t[2])];
        for (const Vec2& p : {a, b, c}) cap.points.push_back(place(p, top));
        for (const Vec2& p : {a, c, b}) cap.points.push_back(place(p, bottom));
        if (!cap.uvs.empty()) cap.uvs.insert(cap.uvs.end(), 6, Vec2{std::nan(""), std::nan("")});
    }
    Slot& side = sideSlot.empty() ? cap : slot(sideSlot);
    const auto ring = [&](const std::vector<Vec2>& r) {
        for (std::size_t i = 0; i < r.size(); ++i) {
            const Vec2 p = r[i];
            const Vec2 q = r[(i + 1) % r.size()];
            const Vec3 b0 = place(p, bottom);
            const Vec3 b1 = place(q, bottom);
            const Vec3 t1 = place(q, top);
            const Vec3 t0 = place(p, top);
            for (const Vec3& v : {b0, b1, t1, b0, t1, t0}) side.points.push_back(v);
            if (!side.uvs.empty()) side.uvs.insert(side.uvs.end(), 6, Vec2{std::nan(""), std::nan("")});
        }
    };
    ring(outline);
    for (const auto& hole : holes) ring(hole);
}

// Adds a profile swept along a path: sections joined into quads, capped at the ends when not closed.
void MeshBuilder::addSweep(const Sweep& sweep, std::string_view slotName)
{
    std::vector<SweepFace> faces;
    if (!sweepFaces(sweep, faces)) return;
    Slot& s = slot(slotName);
    if (s.uvs.empty() && !s.points.empty()) s.uvs.assign(s.points.size(), Vec2{std::nan(""), std::nan("")});
    for (const SweepFace& face : faces) {
        const std::vector<std::array<int, 3>> triangles =
            face.ring.size() == 4 ? std::vector<std::array<int, 3>>{{0, 1, 2}, {0, 2, 3}} : triangulate(face.ring, {});
        for (const auto& t : triangles) {
            for (const int k : t) {
                s.points.push_back(face.ring[static_cast<std::size_t>(k)]);
                s.uvs.push_back(face.uvs[static_cast<std::size_t>(k)]);
            }
        }
    }
}

// Adds every prism, face and sweep of a part.
void MeshBuilder::addPart(const BuildPart& part)
{
    for (const PartPrism& p : part.prisms) addPrism(p.outline, p.holes, p.bottom, p.top, p.slot, p.sideSlot);
    for (const PartFace& f : part.faces) addFace(f.outline, f.holes, f.slot);
    for (const PartSweep& s : part.sweeps) addSweep(s.sweep, s.slot);
}

// Adds ready triangles.
void MeshBuilder::addTriangles(const std::vector<Vec3>& points, std::string_view slotName)
{
    Slot& s = slot(slotName);
    const std::size_t whole = points.size() / 3 * 3;
    s.points.insert(s.points.end(), points.begin(), points.begin() + static_cast<std::ptrdiff_t>(whole));
    if (!s.uvs.empty()) s.uvs.insert(s.uvs.end(), whole, Vec2{std::nan(""), std::nan("")});
}

// Adds ready triangles with UVs.
void MeshBuilder::addTrianglesUv(const std::vector<Vec3>& points, const std::vector<Vec2>& uvs, std::string_view slotName)
{
    Slot& s = slot(slotName);
    const std::size_t whole = std::min(points.size(), uvs.size()) / 3 * 3;
    if (s.uvs.empty() && !s.points.empty()) s.uvs.assign(s.points.size(), Vec2{std::nan(""), std::nan("")});
    s.points.insert(s.points.end(), points.begin(), points.begin() + static_cast<std::ptrdiff_t>(whole));
    s.uvs.insert(s.uvs.end(), uvs.begin(), uvs.begin() + static_cast<std::ptrdiff_t>(whole));
}

// True when no triangle was added.
bool MeshBuilder::empty() const
{
    return std::all_of(slots_.begin(), slots_.end(), [](const Slot& s) { return s.points.empty(); });
}

// Turns the gathered triangles into a mesh.
NativeMesh MeshBuilder::build(std::string name, bool keepGaps)
{
    NativeMesh mesh;
    mesh.name = std::move(name);
    bool anyUv = false;
    for (const Slot& s : slots_) {
        for (const Vec2& uv : s.uvs) {
            if (!std::isnan(uv.x)) {
                anyUv = true;
                break;
            }
        }
        if (anyUv) break;
    }
    if (anyUv) mesh.uvs.emplace_back();
    for (const Slot& s : slots_) {
        const std::uint32_t first = static_cast<std::uint32_t>(mesh.indices.size());
        for (std::size_t t = 0; t + 2 < s.points.size(); t += 3) {
            const Vec3 a = s.points[t];
            const Vec3 b = s.points[t + 1];
            const Vec3 c = s.points[t + 2];
            const Vec3 n = cross(sub(b, a), sub(c, a));
            const double size = length(n);
            if (size < 1e-14) continue;
            const Float3 normal = toFloat(scale(n, 1.0 / size));
            for (std::size_t k = 0; k < 3; ++k) {
                mesh.indices.push_back(static_cast<std::uint32_t>(mesh.positions.size()));
                mesh.positions.push_back(toFloat(s.points[t + k]));
                mesh.normals.push_back(normal);
                if (anyUv) {
                    Vec2 uv = s.uvs.empty() ? Vec2{std::nan(""), std::nan("")} : s.uvs[t + k];
                    if (std::isnan(uv.x) && !keepGaps) uv = {0.0, 0.0};
                    mesh.uvs[0].push_back({static_cast<float>(uv.x), static_cast<float>(uv.y)});
                }
            }
        }
        const std::uint32_t count = static_cast<std::uint32_t>(mesh.indices.size()) - first;
        if (count > 0) mesh.submeshes.push_back({first, count, s.name});
    }
    slots_.clear();
    return mesh;
}

// The mesh, with gaps in the UVs as zeros.
NativeMesh MeshBuilder::take(std::string name)
{
    return build(std::move(name), false);
}

// The mesh, with gaps in the UVs as NaN.
NativeMesh MeshBuilder::takeKeepingUvGaps(std::string name)
{
    return build(std::move(name), true);
}

// Moves a mesh so its pivot is at the origin.
NativeMatrix moveMeshToPivot(NativeMesh& mesh, Vec3 origin, double rotationZRadians)
{
    const double c = std::cos(-rotationZRadians);
    const double s = std::sin(-rotationZRadians);
    const auto turn = [&](Float3& p) {
        const double x = p.x * c - p.y * s;
        const double y = p.x * s + p.y * c;
        p.x = static_cast<float>(x);
        p.y = static_cast<float>(y);
    };
    for (Float3& p : mesh.positions) {
        p.x = static_cast<float>(p.x - origin.x);
        p.y = static_cast<float>(p.y - origin.y);
        p.z = static_cast<float>(p.z - origin.z);
        turn(p);
    }
    for (Float3& n : mesh.normals) turn(n);
    for (Float4& t : mesh.tangents) {
        Float3 v{t.x, t.y, t.z};
        turn(v);
        t.x = v.x;
        t.y = v.y;
        t.z = v.z;
    }
    for (auto& hull : mesh.hulls) {
        for (Float3& p : hull) {
            p.x = static_cast<float>(p.x - origin.x);
            p.y = static_cast<float>(p.y - origin.y);
            p.z = static_cast<float>(p.z - origin.z);
            turn(p);
        }
    }
    const double cr = std::cos(rotationZRadians);
    const double sr = std::sin(rotationZRadians);
    return {cr, sr, 0, 0, -sr, cr, 0, 0, 0, 0, 1, 0, origin.x, origin.y, origin.z, 1};
}

}

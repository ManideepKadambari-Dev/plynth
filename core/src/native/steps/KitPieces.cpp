#include "plynth/core/native/NativeKit.h"

#include "../NativeWeld.h"
#include "Bevel.h"
#include "KitCut.h"
#include "Normals.h"
#include "Sha1.h"
#include "StepSupport.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

namespace plynth {

namespace {

constexpr std::string_view kCutMark = "|cut";
constexpr double kCutterMargin = 0.01;

// A ring of a kit solid as the faces are made from it: outline anticlockwise, holes clockwise, with the edge of each
// point's face.
struct Ring {
    std::vector<Vec2> points;
    std::vector<KitEdge> edges;
    std::vector<Vec2> slope;
};

// Turns the rings of a solid so the outline runs anticlockwise and the holes clockwise, which the faces need.
std::vector<Ring> orientedRings(const KitSolid& solid)
{
    std::vector<const KitRing*> source{&solid.outline};
    for (const KitRing& hole : solid.holes) source.push_back(&hole);
    std::vector<Ring> result;
    for (std::size_t k = 0; k < source.size(); ++k) {
        const KitRing& ring = *source[k];
        Ring r;
        r.points = ring.points;
        r.edges = ring.edges;
        r.slope = ring.slope;
        const double area = ring.points.size() >= 3 ? nativegeo::ringArea(ring.points) : 0.0;
        if (area == 0.0 || (area > 0.0) == (k == 0) || ring.edges.size() != ring.points.size()) {
            result.push_back(std::move(r));
            continue;
        }
        const std::size_t n = ring.points.size();
        std::reverse(r.points.begin(), r.points.end());
        if (!r.slope.empty()) std::reverse(r.slope.begin(), r.slope.end());
        for (std::size_t i = 0; i < n; ++i) r.edges[i] = ring.edges[(n + n - 2 - i) % n];
        result.push_back(std::move(r));
    }
    return result;
}

// The slot a face has while the piece is made: a face on a cut line between two pieces is marked so the bevel leaves its
// edges alone.
std::string workSlot(const KitEdge& edge)
{
    return edge.cut ? edge.slot + std::string(kCutMark) : edge.slot;
}

bool isCut(const std::string& slot)
{
    return slot.size() > kCutMark.size() && slot.compare(slot.size() - kCutMark.size(), kCutMark.size(), kCutMark) == 0;
}

std::string plainSlot(const std::string& slot)
{
    return isCut(slot) ? slot.substr(0, slot.size() - kCutMark.size()) : slot;
}

// The prism of one solid: its top and bottom with (x, y) UVs, and a side face for each ring edge with u along the face
// from the piece's origin and v up.
NativeMesh solidMesh(const KitSolid& solid, const std::string& name)
{
    MeshBuilder builder;
    const std::vector<Ring> rings = orientedRings(solid);
    const double z0 = solid.bottom;
    const double z1 = solid.height;
    const double rise = z1 - z0;
    bool leans = false;
    for (const Ring& r : rings) leans = leans || !r.slope.empty();

    std::vector<std::vector<Vec2>> bottoms;
    std::vector<std::vector<Vec2>> tops;
    for (const Ring& r : rings) {
        std::vector<Vec2> top;
        for (std::size_t i = 0; i < r.points.size(); ++i) {
            const Vec2 sl = r.slope.empty() ? Vec2{} : r.slope[i];
            top.push_back({r.points[i].x + sl.x * rise, r.points[i].y + sl.y * rise});
        }
        bottoms.push_back(r.points);
        tops.push_back(std::move(top));
    }
    const auto flatten = [](const std::vector<std::vector<Vec2>>& rs) {
        std::vector<Vec2> flat;
        for (const auto& ring : rs) flat.insert(flat.end(), ring.begin(), ring.end());
        return flat;
    };
    const std::vector<Vec2> flatBottom = flatten(bottoms);
    const std::vector<Vec2> flatTop = flatten(tops);

    const auto cap = [&](const std::vector<std::vector<Vec2>>& rs, const std::vector<Vec2>& flat, double z, bool up) {
        const std::vector<std::vector<Vec2>> holes(rs.begin() + 1, rs.end());
        std::vector<Vec3> points;
        std::vector<Vec2> uvs;
        for (const auto& t : nativegeo::triangulate(rs.front(), holes)) {
            const std::array<int, 3> order = up ? t : std::array<int, 3>{t[0], t[2], t[1]};
            for (const int k : order) {
                const Vec2 p = flat[static_cast<std::size_t>(k)];
                points.push_back({p.x, p.y, z});
                uvs.push_back({p.x, p.y});
            }
        }
        builder.addTrianglesUv(points, uvs, solid.topSlot);
    };
    if (rise > 1e-9 && !rings.empty() && bottoms.front().size() >= 3) {
        cap(tops, flatTop, z1, true);
        cap(leans ? bottoms : tops, leans ? flatBottom : flatTop, z0, false);
    }

    for (const Ring& r : rings) {
        const std::size_t n = r.points.size();
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t j = (i + 1) % n;
            const Vec2 a = r.points[i];
            const Vec2 b = r.points[j];
            const double len = std::hypot(b.x - a.x, b.y - a.y);
            if (len < 1e-9 || rise < 1e-9) continue;
            const double dx = (b.x - a.x) / len;
            const double dy = (b.y - a.y) / len;
            const Vec2 sa = r.slope.empty() ? Vec2{} : r.slope[i];
            const Vec2 sb = r.slope.empty() ? Vec2{} : r.slope[j];
            const Vec3 b0{a.x, a.y, z0}, b1{b.x, b.y, z0};
            const Vec3 t1{b.x + sb.x * rise, b.y + sb.y * rise, z1};
            const Vec3 t0{a.x + sa.x * rise, a.y + sa.y * rise, z1};
            const auto uvOf = [&](const Vec3& p) { return Vec2{p.x * dx + p.y * dy, p.z}; };
            const std::string slot = r.edges.size() == n ? workSlot(r.edges[i]) : solid.topSlot;
            builder.addTrianglesUv({b0, b1, t1, b0, t1, t0}, {uvOf(b0), uvOf(b1), uvOf(t1), uvOf(b0), uvOf(t1), uvOf(t0)}, slot);
        }
    }
    return builder.take(name);
}

// Adds the triangles of a mesh, with their UVs and slots, to a builder.
void addMesh(MeshBuilder& builder, const NativeMesh& mesh)
{
    const bool hasUv = !mesh.uvs.empty() && mesh.uvs[0].size() == mesh.positions.size();
    for (const NativeSubmesh& sub : mesh.submeshes) {
        std::vector<Vec3> points;
        std::vector<Vec2> uvs;
        for (std::uint32_t k = sub.firstIndex; k < sub.firstIndex + sub.indexCount; ++k) {
            const Float3& p = mesh.positions[mesh.indices[k]];
            points.push_back({p.x, p.y, p.z});
            const Float2 uv = hasUv ? mesh.uvs[0][mesh.indices[k]] : Float2{};
            uvs.push_back({uv.x, uv.y});
        }
        builder.addTrianglesUv(points, uvs, sub.slot);
    }
}

// Whether a cutter's points come near the bounds of a mesh.
bool reaches(const OpeningBuild& opening, const NativeMesh& mesh)
{
    if (mesh.positions.empty()) return false;
    Vec3 lo{1e300, 1e300, 1e300};
    Vec3 hi{-1e300, -1e300, -1e300};
    for (const auto* ring : {&opening.cutter.right, &opening.cutter.left}) {
        for (const Vec3& p : *ring) {
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
    }
    return lo.x <= mesh.boundsMax.x + kCutterMargin && hi.x >= mesh.boundsMin.x - kCutterMargin &&
           lo.y <= mesh.boundsMax.y + kCutterMargin && hi.y >= mesh.boundsMin.y - kCutterMargin &&
           lo.z <= mesh.boundsMax.z + kCutterMargin && hi.z >= mesh.boundsMin.z - kCutterMargin;
}

// Puts the triangles of a mesh in the order of the piece's generic slots, with the cut marks taken off.
void orderSlots(NativeMesh& mesh, const std::vector<std::string>& order)
{
    std::vector<std::string> slots = nativekit::triangleSlots(mesh);
    for (std::string& s : slots) s = plainSlot(s);
    const auto rank = [&](const std::string& s) {
        const auto it = std::find(order.begin(), order.end(), s);
        return it == order.end() ? order.size() : static_cast<std::size_t>(it - order.begin());
    };
    std::vector<std::size_t> triangles(slots.size());
    for (std::size_t i = 0; i < triangles.size(); ++i) triangles[i] = i;
    std::stable_sort(triangles.begin(), triangles.end(), [&](std::size_t a, std::size_t b) { return rank(slots[a]) < rank(slots[b]); });
    std::vector<std::uint32_t> indices;
    std::vector<std::string> sorted;
    for (const std::size_t t : triangles) {
        indices.insert(indices.end(), mesh.indices.begin() + static_cast<std::ptrdiff_t>(t * 3), mesh.indices.begin() + static_cast<std::ptrdiff_t>(t * 3 + 3));
        sorted.push_back(slots[t]);
    }
    mesh.indices = std::move(indices);
    mesh.submeshes.clear();
    for (std::size_t t = 0; t < sorted.size(); ++t) {
        if (mesh.submeshes.empty() || mesh.submeshes.back().slot != sorted[t]) {
            mesh.submeshes.push_back({static_cast<std::uint32_t>(t * 3), 0, sorted[t]});
        }
        mesh.submeshes.back().indexCount += 3;
    }
}

bool isFlatKind(KitPieceKind kind)
{
    return kind == KitPieceKind::Floor || kind == KitPieceKind::Ceiling;
}

double toLinear(float c)
{
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

// The neutral material of a generic slot: the look of the top for S0, of a wall's inside for the others.
NativeMaterial neutralMaterial(const std::string& slot)
{
    const std::array<float, 3> colour = slot == "S0" ? std::array<float, 3>{0.60f, 0.59f, 0.57f} : std::array<float, 3>{0.82f, 0.80f, 0.77f};
    NativeMaterial m;
    m.key = slot;
    m.slot = slot;
    m.baseColour = {static_cast<float>(toLinear(colour[0])), static_cast<float>(toLinear(colour[1])), static_cast<float>(toLinear(colour[2])), 1.0f};
    m.roughness = 0.9f;
    Sha1 sha;
    sha.add(m.key);
    sha.add(m.baseColour.data(), sizeof(float) * 4);
    sha.add(&m.roughness, sizeof(float));
    m.hash = sha.finish();
    return m;
}

double turnDegrees(double degrees)
{
    double d = std::fmod(degrees, 360.0);
    if (d < 0.0) d += 360.0;
    return d;
}

// Takes the meshes no instance uses out of a scene and renumbers the instances.
void dropUnusedMeshes(NativeScene& scene)
{
    std::vector<char> used(scene.meshes.size(), 0);
    for (const NativeInstance& instance : scene.instances) {
        if (instance.mesh < used.size()) used[instance.mesh] = 1;
    }
    std::vector<std::size_t> moved(scene.meshes.size(), 0);
    std::vector<NativeMesh> kept;
    for (std::size_t i = 0; i < scene.meshes.size(); ++i) {
        if (!used[i]) continue;
        moved[i] = kept.size();
        kept.push_back(std::move(scene.meshes[i]));
    }
    scene.meshes = std::move(kept);
    for (NativeInstance& instance : scene.instances) {
        if (instance.mesh < moved.size()) instance.mesh = moved[instance.mesh];
    }
}

// Says whether the kit replaces a shell instance: its kind is covered, it is not a library asset and, for a stair, the kit
// holds that stair.
bool covered(const NativeInstance& instance, const std::vector<std::string>& covers, const ModularKit& kit)
{
    if (instance.library || std::find(covers.begin(), covers.end(), instance.kind) == covers.end()) return false;
    if (instance.kind == "stair") {
        return std::find(kit.coveredStairs.begin(), kit.coveredStairs.end(), instance.id) != kit.coveredStairs.end();
    }
    return true;
}

}

NativeKitPieceMesh makeKitPieceMesh(const KitPiece& piece, const NativeKitOptions& options)
{
    NativeKitPieceMesh made;
    MeshBuilder joined;
    std::vector<nativekit::KitCutOpening> cuts;
    for (const KitOpening& opening : piece.openings) {
        if (opening.opening.uncut) continue;
        std::string slot = opening.materials.revealSlot;
        if (slot.empty()) slot = piece.slotNames.empty() ? std::string("S0") : piece.slotNames.front();
        cuts.push_back({&opening.opening, slot});
    }
    for (std::size_t s = 0; s < piece.solids.size(); ++s) {
        NativeMesh solid = solidMesh(piece.solids[s], piece.mesh);
        if (solid.indices.empty()) continue;
        nativekit::computeBounds(solid);
        std::vector<nativekit::KitCutOpening> reaching;
        for (const nativekit::KitCutOpening& cut : cuts) {
            if (reaches(*cut.opening, solid)) reaching.push_back(cut);
        }
        if (!reaching.empty()) {
            NativeMesh cut;
            std::vector<Id> failed;
            if (!nativekit::cutKitSolid(solid, reaching, cut, failed)) {
                made.status = fail(ErrorCode::InvalidValue, "The openings could not be cut into the kit piece " + piece.id + ".");
                return made;
            }
            for (const Id& id : failed) made.openingsNotCut.push_back(id);
            solid = std::move(cut);
        }
        addMesh(joined, solid);
    }
    NativeMesh mesh = joined.take(piece.mesh);
    if (mesh.indices.empty()) {
        made.status = fail(ErrorCode::InvalidValue, "The kit piece " + piece.id + " has no faces.");
        return made;
    }
    if (options.bevelWidth > 0.0 && !isFlatKind(piece.kind)) {
        nativekit::BevelParams params;
        params.width = options.bevelWidth;
        params.segments = options.bevelSegments;
        params.skipRegion = [](Vec3, const std::string& slot) { return isCut(slot); };
        const BuildPlan noPlan;
        nativekit::SlotLooks looks(noPlan);
        nativekit::bevelMesh(mesh, params, looks);
    }
    nativekit::weightedNormals(mesh);
    orderSlots(mesh, piece.slotNames);
    for (const CollisionPiece& shape : piece.collision) {
        if (shape.outline.size() < 3 || shape.top - shape.bottom < 1e-4) continue;
        std::vector<Float3> hull;
        for (const double z : {shape.bottom, shape.top}) {
            for (const Vec2& p : shape.outline) hull.push_back({static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(z)});
        }
        mesh.hulls.push_back(std::move(hull));
    }
    mesh.collision = mesh.hulls.empty() ? AssemblyCollision::None : AssemblyCollision::Ucx;
    nativeweld::weldVertices(mesh);
    mesh.name = piece.mesh;
    setMeshHash(mesh);
    made.mesh = std::move(mesh);
    return made;
}

NativeKitAdded addKitToScene(NativeScene& scene, const ModularKit& kit, const NativeKitOptions& options)
{
    NativeKitAdded added;
    added.covers = kitCovers(kit);

    // The pieces.
    std::map<std::string, std::size_t> meshOf;
    for (const KitPiece& piece : kit.pieces) {
        NativeKitPieceMesh made = makeKitPieceMesh(piece, options);
        if (!made.status.ok()) {
            added.status = made.status;
            return added;
        }
        added.triangles += meshTriangles(made.mesh);
        meshOf[piece.id] = scene.meshes.size();
        scene.meshes.push_back(std::move(made.mesh));
        ++added.pieces;
        for (const std::string& slot : piece.slotNames) {
            if (std::none_of(scene.materials.begin(), scene.materials.end(), [&](const NativeMaterial& m) { return m.key == slot; })) {
                scene.materials.push_back(neutralMaterial(slot));
            }
        }
    }

    // What the kit replaces.
    const std::size_t before = scene.instances.size();
    std::erase_if(scene.instances, [&](const NativeInstance& instance) { return covered(instance, added.covers, kit); });
    added.removedInstances = static_cast<int>(before - scene.instances.size());

    // The placements.
    std::map<std::string, const KitPiece*> pieceById;
    for (const KitPiece& piece : kit.pieces) pieceById[piece.id] = &piece;
    std::map<std::string, std::string> keyOfSlot;
    std::map<std::string, std::string> keyOfCatalog;
    for (const NativeMaterial& m : scene.materials) {
        keyOfSlot.emplace(m.slot, m.key);
        if (!m.library.empty()) keyOfCatalog.emplace(m.library, m.key);
    }
    std::map<std::string, int> counter;
    for (const KitPlacement& placement : kit.placements) {
        const auto piece = pieceById.find(placement.piece);
        if (piece == pieceById.end()) continue;
        const NativeMesh& mesh = scene.meshes[meshOf[placement.piece]];
        NativeInstance instance;
        instance.mesh = meshOf[placement.piece];
        AssemblyTransform transform;
        transform.location = placement.location;
        transform.rotationZDegrees = turnDegrees(placement.rotationZ * 180.0 / 3.14159265358979323846);
        instance.transform = nativeMatrix(transform);
        instance.object = "Kit_" + placement.piece + "_" + std::to_string(counter[placement.piece]++);
        instance.kind = "kit";
        instance.id = placement.piece;
        instance.floor = placement.floor;
        instance.group = "shell";
        const std::vector<std::string>& names = piece->second->slotNames;
        for (const NativeSubmesh& sub : mesh.submeshes) {
            std::string key;
            const auto at = std::find(names.begin(), names.end(), sub.slot);
            if (at != names.end()) {
                const std::size_t i = static_cast<std::size_t>(at - names.begin());
                if (i < placement.slotNames.size()) {
                    const auto bySlot = keyOfSlot.find(placement.slotNames[i]);
                    if (bySlot != keyOfSlot.end()) key = bySlot->second;
                }
                if (key.empty() && i < placement.materials.size()) {
                    const auto byCatalog = keyOfCatalog.find(placement.materials[i]);
                    if (byCatalog != keyOfCatalog.end()) key = byCatalog->second;
                }
            }
            instance.materials.push_back(std::move(key));
        }
        scene.instances.push_back(std::move(instance));
        ++added.placements;
    }
    dropUnusedMeshes(scene);
    return added;
}

std::string nativeKitLayoutText(const ModularKit& kit, std::string_view projectName, std::string_view kitFile)
{
    return kitLayoutToJson(kit, projectName, kitFile).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
}

}

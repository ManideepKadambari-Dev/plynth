#include "StepSupport.h"

namespace plynth {

namespace {

using namespace nativegeo;
using namespace nativesteps;

constexpr double kFlat = 0.999;
constexpr double kLevel = 1e-4;

// True when a point lies inside a ring, by counting crossings.
bool insideRing(Vec2 p, const std::vector<Vec2>& ring)
{
    bool inside = false;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2 a = ring[i];
        const Vec2 b = ring[(i + ring.size() - 1) % ring.size()];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) inside = !inside;
    }
    return inside;
}

// True when a point lies in one of the polygons: inside an outline and in none of its holes.
bool insidePolygons(Vec2 p, const std::vector<WorldPolygon>& polygons)
{
    for (const WorldPolygon& polygon : polygons) {
        if (!insideRing(p, polygon.outline)) continue;
        bool inHole = false;
        for (const auto& hole : polygon.holes) inHole = inHole || insideRing(p, hole);
        if (!inHole) return true;
    }
    return false;
}

// The index in a ring after it was turned round for the edge that stood at index i before.
std::size_t turnedIndex(std::size_t i, std::size_t n) { return (n + n - 2 - i) % n; }

// Adds the side faces of one ring from z0 to z1.
void addSides(MeshBuilder& builder, const std::vector<Vec2>& original, bool outer, const std::vector<SlabSide>& sides,
              const std::vector<SlabFaceJoinInfo>& joins, double z0, double z1, const std::string& edgeSlot,
              const std::string& wellSlot)
{
    const std::size_t n = original.size();
    const bool turned = (ringArea(original) > 0.0) != outer;
    std::vector<Vec2> ring = original;
    if (turned) std::reverse(ring.begin(), ring.end());
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t source = turned ? turnedIndex(i, n) : i;
        const SlabSide side = sides[source];
        const SlabFaceJoinInfo* join = source < joins.size() ? &joins[source] : nullptr;
        const std::string& slot = join && !join->slot.empty() ? join->slot : (side == SlabSide::Edge ? edgeSlot : wellSlot);
        const std::size_t j = (i + 1) % n;
        const Vec2 a = ring[i];
        const Vec2 b = ring[j];
        const double len = std::hypot(b.x - a.x, b.y - a.y);
        const double start = join ? join->u : 0.0;
        const double first = turned ? start + len : start;
        const double second = turned ? start : start + len;
        const Vec3 b0{a.x, a.y, z0}, b1{b.x, b.y, z0}, t1{b.x, b.y, z1}, t0{a.x, a.y, z1};
        builder.addTrianglesUv({b0, b1, t1, b0, t1, t0}, {{first, z0}, {second, z0}, {second, z1}, {first, z0}, {second, z1}, {first, z1}}, slot);
    }
}

// Adds a flat polygon at z, facing up or down, with UVs on the world plane (y turned for faces that look down).
void addFlat(MeshBuilder& builder, const WorldPolygon& polygon, double z, bool up, const std::string& slot)
{
    std::vector<Vec2> outline = cleanRing(polygon.outline);
    std::vector<std::vector<Vec2>> holes;
    for (const auto& hole : polygon.holes) {
        std::vector<Vec2> clean = cleanRing(hole);
        if (clean.size() >= 3) holes.push_back(std::move(clean));
    }
    if (outline.size() < 3) return;
    std::vector<Vec2> flat = outline;
    for (const auto& hole : holes) flat.insert(flat.end(), hole.begin(), hole.end());
    std::vector<Vec3> points;
    std::vector<Vec2> uvs;
    for (const auto& t : triangulate(outline, holes)) {
        const std::array<int, 3> order = up ? t : std::array<int, 3>{t[0], t[2], t[1]};
        for (const int k : order) {
            const Vec2 p = flat[static_cast<std::size_t>(k)];
            points.push_back({p.x, p.y, z});
            uvs.push_back({p.x, up ? p.y : -p.y});
        }
    }
    builder.addTrianglesUv(points, uvs, slot);
}

// The part of a polygon on one side of the line from a to b: the left side when left is true.
std::vector<Vec2> clipHalf(const std::vector<Vec2>& poly, Vec2 a, Vec2 b, bool left)
{
    const auto side = [&](Vec2 p) {
        const double v = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
        return left ? v : -v;
    };
    std::vector<Vec2> out;
    for (std::size_t i = 0; i < poly.size(); ++i) {
        const Vec2 cur = poly[i];
        const Vec2 prev = poly[(i + poly.size() - 1) % poly.size()];
        const double sc = side(cur);
        const double sp = side(prev);
        if ((sc >= 0.0) != (sp >= 0.0)) {
            const double t = sp / (sp - sc);
            out.push_back({prev.x + (cur.x - prev.x) * t, prev.y + (cur.y - prev.y) * t});
        }
        if (sc >= 0.0) out.push_back(cur);
    }
    return out;
}

// The area of a polygon, positive when it turns left.
double areaOf(const std::vector<Vec2>& poly)
{
    double sum = 0.0;
    for (std::size_t i = 0; i < poly.size(); ++i) {
        const Vec2 a = poly[i];
        const Vec2 b = poly[(i + 1) % poly.size()];
        sum += a.x * b.y - a.y * b.x;
    }
    return sum / 2.0;
}

// What is left of a convex polygon once a triangle is taken out of it, as convex pieces that turn the way the polygon
// does.
std::vector<std::vector<Vec2>> takeTriangleOut(const std::vector<Vec2>& poly, std::array<Vec2, 3> cut)
{
    if (areaOf({cut[0], cut[1], cut[2]}) < 0.0) std::swap(cut[1], cut[2]);
    std::vector<std::vector<Vec2>> pieces;
    std::vector<Vec2> rest = poly;
    for (std::size_t i = 0; i < 3 && rest.size() >= 3; ++i) {
        std::vector<Vec2> outside = clipHalf(rest, cut[i], cut[(i + 1) % 3], false);
        if (outside.size() >= 3 && std::fabs(areaOf(outside)) > 1e-9) pieces.push_back(std::move(outside));
        rest = clipHalf(rest, cut[i], cut[(i + 1) % 3], true);
    }
    return pieces;
}

// The flat triangles of a walls object at height z that look up or down, as three points each.
std::vector<std::array<Vec3, 3>> wallCaps(const NativeWorkObject* walls, double z, bool up, const std::vector<WorldPolygon>& polygons,
                                          const std::vector<WorldPolygon>& keepOut)
{
    std::vector<std::array<Vec3, 3>> caps;
    if (!walls) return caps;
    const NativeMesh& mesh = walls->mesh;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        std::array<Vec3, 3> tri{};
        for (std::size_t k = 0; k < 3; ++k) {
            const Float3& p = mesh.positions[mesh.indices[i + k]];
            tri[k] = {p.x, p.y, p.z};
        }
        if (std::fabs(tri[0].z - z) > kLevel || std::fabs(tri[1].z - z) > kLevel || std::fabs(tri[2].z - z) > kLevel) continue;
        const Vec3 n = triangleNormal(tri[0], tri[1], tri[2]);
        if ((up ? n.z : -n.z) < kFlat) continue;
        const Vec2 middle{(tri[0].x + tri[1].x + tri[2].x) / 3.0, (tri[0].y + tri[1].y + tri[2].y) / 3.0};
        if (!insidePolygons(middle, polygons) || insidePolygons(middle, keepOut)) continue;
        caps.push_back(tri);
    }
    return caps;
}

// Builds the slab object of one floor.
bool makeSlab(NativeBuildContext& context, std::size_t index, const std::vector<SlabPolygonJoinInfo>& joins)
{
    const BuildPlan& plan = *context.input->plan;
    const FloorBuild& floor = plan.floors[index];
    const SlabBuild& slab = floor.slab;
    const FloorMaterials* materials = materialsOf(plan, floor.id);
    const auto slotOr = [](const std::string& slot, std::string_view fallback) { return slot.empty() ? std::string(fallback) : slot; };
    const std::string edge = slotOr(materials ? materials->slab.edgeSlot : std::string(), kExteriorWallSlot);
    const std::string well = slotOr(materials ? materials->slab.wellSlot : std::string(), kStairWellSlot);
    const std::string under = slotOr(materials ? materials->slab.undersideSlot : std::string(), kSoffitSlot);

    if (slab.sides.size() != slab.polygons.size()) {
        addProblem(context, "slab_failed", BuildSeverity::Error,
                   "The slab of floor " + floor.id + " could not be built: " + std::to_string(slab.polygons.size()) +
                       " polygons but " + std::to_string(slab.sides.size()) + " side lists.",
                   floor.id, floor.id, "slabs");
        return false;
    }
    MeshBuilder builder;
    for (std::size_t p = 0; p < slab.polygons.size(); ++p) {
        const WorldPolygon& polygon = slab.polygons[p];
        const SlabPolygonSides& sides = slab.sides[p];
        const SlabPolygonJoinInfo none;
        const SlabPolygonJoinInfo& join = p < joins.size() ? joins[p] : none;
        if (sides.outline.size() != polygon.outline.size() || sides.holes.size() != polygon.holes.size()) {
            addProblem(context, "slab_failed", BuildSeverity::Error,
                       "The slab of floor " + floor.id + " could not be built: a ring has no matching side names.", floor.id,
                       floor.id, "slabs");
            return false;
        }
        if (polygon.outline.size() < 3 || std::fabs(ringArea(polygon.outline)) < 1e-9) {
            addProblem(context, "slab_failed", BuildSeverity::Error,
                       "The slab of floor " + floor.id + " could not be built: a ring has no area.", floor.id, floor.id, "slabs");
            return false;
        }
        addSides(builder, polygon.outline, true, sides.outline, join.outline, slab.bottom, slab.top, edge, well);
        for (std::size_t h = 0; h < polygon.holes.size(); ++h) {
            if (sides.holes[h].size() != polygon.holes[h].size() || polygon.holes[h].size() < 3) continue;
            const std::vector<SlabFaceJoinInfo> noJoins;
            addSides(builder, polygon.holes[h], false, sides.holes[h], h < join.holes.size() ? join.holes[h] : noJoins,
                     slab.bottom, slab.top, edge, well);
        }
    }
    for (const WorldPolygon& polygon : slab.undersides) addFlat(builder, polygon, slab.bottom, false, under);
    for (const WorldPolygon& polygon : slab.tops) addFlat(builder, polygon, slab.top, true, edge);

    // Cover faces: under the wall tops of the floor and over the wall bottoms of the floor above.
    const NativeWorkObject* below = findObject(context, "walls", floor.id);
    const NativeWorkObject* above = index + 1 < plan.floors.size() ? findObject(context, "walls", plan.floors[index + 1].id) : nullptr;
    for (const auto& cap : wallCaps(below, slab.bottom, true, slab.polygons, slab.undersides)) {
        builder.addTrianglesUv({cap[2], cap[1], cap[0]}, {{cap[2].x, -cap[2].y}, {cap[1].x, -cap[1].y}, {cap[0].x, -cap[0].y}}, edge);
    }
    // The doorways of the floor above that stand at this slab's top have a threshold of their own, so the cover under
    // the wall is not laid there: two faces would lie in one plane.
    std::vector<std::array<Vec2, 3>> thresholds;
    if (index + 1 < plan.floors.size()) {
        const FloorBuild& next = plan.floors[index + 1];
        for (const OpeningBuild& opening : next.openings) {
            if (opening.threshold.size() < 3 || std::fabs(next.elevation + opening.sill - slab.top) > 1e-3) continue;
            for (const auto& t : triangulate(opening.threshold, {})) {
                thresholds.push_back({opening.threshold[t[0]], opening.threshold[t[1]], opening.threshold[t[2]]});
            }
        }
    }
    for (const auto& cap : wallCaps(above, slab.top, false, slab.polygons, slab.tops)) {
        std::vector<std::vector<Vec2>> pieces{{{cap[0].x, cap[0].y}, {cap[1].x, cap[1].y}, {cap[2].x, cap[2].y}}};
        for (const std::array<Vec2, 3>& cut : thresholds) {
            std::vector<std::vector<Vec2>> next;
            for (const std::vector<Vec2>& piece : pieces) {
                for (std::vector<Vec2>& left : takeTriangleOut(piece, cut)) next.push_back(std::move(left));
            }
            pieces = std::move(next);
        }
        for (const std::vector<Vec2>& piece : pieces) {
            for (std::size_t k = 1; k + 1 < piece.size(); ++k) {
                const Vec3 p0{piece[0].x, piece[0].y, cap[0].z};
                const Vec3 p1{piece[k].x, piece[k].y, cap[0].z};
                const Vec3 p2{piece[k + 1].x, piece[k + 1].y, cap[0].z};
                builder.addTrianglesUv({p2, p1, p0}, {{p2.x, p2.y}, {p1.x, p1.y}, {p0.x, p0.y}}, edge);
            }
        }
    }

    NativeMesh mesh = builder.take(floor.id + "_Slab");
    if (mesh.indices.empty()) return true;
    context.objects.push_back(workObject(floor.id + "_Slab", "slab", floor.id, floor.id, "shell", false, std::move(mesh)));
    ++context.counts.slabs;
    return true;
}

class SlabsStep final : public NativeStep {
public:
    std::string_view id() const override { return "slabs"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return 110; }

    // Lays the slab above every floor that has one.
    Status run(NativeBuildContext& context) const override
    {
        const BuildPlan& plan = *context.input->plan;
        const std::vector<std::vector<SlabPolygonJoinInfo>> joins = slabFaceJoins(plan);
        for (std::size_t i = 0; i < plan.floors.size(); ++i) {
            if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The build was cancelled.");
            const SlabBuild& slab = plan.floors[i].slab;
            if (slab.polygons.empty() && slab.undersides.empty() && slab.tops.empty()) continue;
            makeSlab(context, i, i < joins.size() ? joins[i] : std::vector<SlabPolygonJoinInfo>{});
        }
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<SlabsStep>());

}

}

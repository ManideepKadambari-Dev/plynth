#include "StepSupport.h"

#include "../NativeWeld.h"

namespace plynth {

namespace {

using namespace nativegeo;
using namespace nativesteps;

constexpr double kJoin = 1e-5;

// A ring of a wall solid as the faces are made from it: outline anticlockwise, holes clockwise, with the edges in the order
// of the points.
struct Ring {
    std::vector<Vec2> points;
    std::vector<WallEdge> edges;
    std::vector<Vec2> slope; // empty when the solid does not lean
    std::vector<bool> down;  // the face runs against the u of its edge
};

// A side face of a wall solid that stands straight up, kept so touching solids can be joined.
struct SideFace {
    Vec3 origin;      // start, z is 0
    Vec3 direction;   // unit, level
    double length = 0.0;
    double low = 0.0;
    double high = 0.0;
    double u0 = 0.0;  // u at the start
    double u1 = 0.0;  // u at the end
    std::string slot;
};

struct Rect {
    double s0, s1, z0, z1;
};

// Turns the rings of a solid so the outline runs anticlockwise and the holes clockwise as the faces need.
std::vector<Ring> orientedRings(const WallSolid& solid)
{
    std::vector<const WallRing*> source{&solid.outline};
    for (const WallRing& hole : solid.holes) source.push_back(&hole);
    std::vector<Ring> result;
    for (std::size_t k = 0; k < source.size(); ++k) {
        const WallRing& ring = *source[k];
        Ring r;
        r.points = ring.points;
        r.edges = ring.edges;
        r.slope = ring.slope;
        r.down.assign(ring.points.size(), false);
        const double area = ring.points.size() >= 3 ? ringArea(ring.points) : 0.0;
        if (area == 0.0 || (area > 0.0) == (k == 0) || ring.edges.size() != ring.points.size()) {
            result.push_back(std::move(r));
            continue;
        }
        const std::size_t n = ring.points.size();
        std::reverse(r.points.begin(), r.points.end());
        if (!r.slope.empty()) std::reverse(r.slope.begin(), r.slope.end());
        for (std::size_t i = 0; i < n; ++i) r.edges[i] = ring.edges[(n + n - 2 - i) % n];
        r.down.assign(n, true);
        result.push_back(std::move(r));
    }
    return result;
}

// The part of a rectangle that lies outside a cut, as up to four rectangles.
std::vector<Rect> subtractRect(const Rect& rect, const Rect& cut)
{
    const double c0 = std::max(cut.s0, rect.s0);
    const double c1 = std::min(cut.s1, rect.s1);
    const double d0 = std::max(cut.z0, rect.z0);
    const double d1 = std::min(cut.z1, rect.z1);
    if (c1 - c0 <= kJoin || d1 - d0 <= kJoin) return {rect};
    std::vector<Rect> out;
    if (c0 > rect.s0 + kJoin) out.push_back({rect.s0, c0, rect.z0, rect.z1});
    if (c1 < rect.s1 - kJoin) out.push_back({c1, rect.s1, rect.z0, rect.z1});
    if (d0 > rect.z0 + kJoin) out.push_back({c0, c1, rect.z0, d0});
    if (d1 < rect.z1 - kJoin) out.push_back({c0, c1, d1, rect.z1});
    return out;
}

// The area two side faces share, as a rectangle in the frame of each.
bool sharedArea(const SideFace& a, const SideFace& b, Rect& inA, Rect& inB)
{
    if (dot(a.direction, b.direction) > -1.0 + kJoin) return false;
    const Vec3 d = sub(b.origin, a.origin);
    if (std::fabs(d.x * a.direction.y - d.y * a.direction.x) > kJoin) return false;
    const double startB = dot(d, a.direction);
    const double lo = std::max(0.0, startB - b.length);
    const double hi = std::min(a.length, startB);
    const double low = std::max(a.low, b.low);
    const double high = std::min(a.high, b.high);
    if (hi - lo <= kJoin || high - low <= kJoin) return false;
    const double p0 = dot(sub(add(a.origin, scale(a.direction, lo)), b.origin), b.direction);
    const double p1 = dot(sub(add(a.origin, scale(a.direction, hi)), b.origin), b.direction);
    inA = {lo, hi, low, high};
    inB = {std::min(p0, p1), std::max(p0, p1), low, high};
    return true;
}

// Adds a rectangle of a side face as two triangles.
void addRect(MeshBuilder& builder, const SideFace& f, const Rect& r)
{
    const auto at = [&](double s, double z) { return Vec3{f.origin.x + f.direction.x * s, f.origin.y + f.direction.y * s, z}; };
    const auto uvAt = [&](double s, double z) { return Vec2{f.u0 + (f.u1 - f.u0) * s / f.length, z}; };
    const Vec3 p0 = at(r.s0, r.z0), p1 = at(r.s1, r.z0), p2 = at(r.s1, r.z1), p3 = at(r.s0, r.z1);
    const Vec2 q0 = uvAt(r.s0, r.z0), q1 = uvAt(r.s1, r.z0), q2 = uvAt(r.s1, r.z1), q3 = uvAt(r.s0, r.z1);
    builder.addTrianglesUv({p0, p1, p2, p0, p2, p3}, {q0, q1, q2, q0, q2, q3}, f.slot);
}

// Builds the walls mesh of one floor. With join, solids that touch lose the faces between them; joined says whether any were
// joined.
NativeMesh wallsMesh(const FloorBuild& floor, const FloorMaterials* materials, bool join, bool& joined)
{
    joined = false;
    MeshBuilder builder;
    const std::string topSlot = materials && !materials->wallTopSlot.empty() ? materials->wallTopSlot : std::string(kWallTopSlot);
    std::vector<std::vector<SideFace>> upright(floor.wallSolids.size());

    for (std::size_t s = 0; s < floor.wallSolids.size(); ++s) {
        const WallSolid& solid = floor.wallSolids[s];
        const std::vector<Ring> rings = orientedRings(solid);
        const double z0 = floor.elevation + solid.bottom;
        const double z1 = floor.elevation + solid.height;
        const double rise = z1 - z0;
        bool leans = false;
        for (const Ring& r : rings) leans = leans || !r.slope.empty();

        std::vector<Vec2> flatBottom;
        std::vector<Vec2> flatTop;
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
        for (const auto& b : bottoms) flatBottom.insert(flatBottom.end(), b.begin(), b.end());
        for (const auto& t : tops) flatTop.insert(flatTop.end(), t.begin(), t.end());

        const auto capUv = [](const Vec3& p, const Vec3&) { return Vec2{p.x, p.y}; };
        const auto capTriangles = [&](const std::vector<std::vector<Vec2>>& rs, const std::vector<Vec2>& flat, double z, bool up) {
            const std::vector<std::vector<Vec2>> holes(rs.begin() + 1, rs.end());
            std::vector<Vec3> points;
            std::vector<Vec2> uvs;
            for (const auto& t : triangulate(rs.front(), holes)) {
                std::array<int, 3> order = up ? t : std::array<int, 3>{t[0], t[2], t[1]};
                for (const int k : order) {
                    const Vec2 p = flat[static_cast<std::size_t>(k)];
                    points.push_back({p.x, p.y, z});
                    uvs.push_back({p.x, p.y});
                }
            }
            builder.addTrianglesUv(points, uvs, topSlot);
        };
        (void)capUv;
        if (rise > 1e-9 && bottoms.front().size() >= 3) {
            capTriangles(tops, flatTop, z1, true);
            capTriangles(leans ? bottoms : tops, leans ? flatBottom : flatTop, z0, false);
        }

        for (const Ring& r : rings) {
            const std::size_t n = r.points.size();
            for (std::size_t i = 0; i < n; ++i) {
                const std::size_t j = (i + 1) % n;
                const WallEdge& edge = r.edges.size() == n ? r.edges[i] : WallEdge{};
                const Vec2 a = r.points[i];
                const Vec2 b = r.points[j];
                const double len = std::hypot(b.x - a.x, b.y - a.y);
                const double first = r.down[i] ? edge.u + len : edge.u;
                const double second = r.down[i] ? edge.u : edge.u + len;
                const Vec2 sa = r.slope.empty() ? Vec2{} : r.slope[i];
                const Vec2 sb = r.slope.empty() ? Vec2{} : r.slope[j];
                const Vec3 b0{a.x, a.y, z0}, b1{b.x, b.y, z0};
                const Vec3 t1{b.x + sb.x * rise, b.y + sb.y * rise, z1};
                const Vec3 t0{a.x + sa.x * rise, a.y + sa.y * rise, z1};
                const std::string slot = edgeSlotOf(edge, materials);
                const bool straight = std::fabs(t0.x - b0.x) < kJoin && std::fabs(t0.y - b0.y) < kJoin &&
                                      std::fabs(t1.x - b1.x) < kJoin && std::fabs(t1.y - b1.y) < kJoin;
                if (straight && len > 1e-9 && rise > 1e-9) {
                    SideFace f;
                    f.origin = {a.x, a.y, 0.0};
                    f.direction = {(b.x - a.x) / len, (b.y - a.y) / len, 0.0};
                    f.length = len;
                    f.low = z0;
                    f.high = z1;
                    f.u0 = first;
                    f.u1 = second;
                    f.slot = slot;
                    upright[s].push_back(std::move(f));
                    continue;
                }
                builder.addTrianglesUv({b0, b1, t1, b0, t1, t0}, {{first, z0}, {second, z0}, {second, z1}, {first, z0}, {second, z1}, {first, z1}}, slot);
            }
        }
    }

    // Touching solids lose the faces between them.
    std::vector<std::vector<std::vector<Rect>>> cuts(upright.size());
    const bool joining = join && upright.size() >= 2;
    for (std::size_t i = 0; i < upright.size(); ++i) cuts[i].resize(upright[i].size());
    for (std::size_t i = 0; i < upright.size() && joining; ++i) {
        for (std::size_t j = i + 1; j < upright.size(); ++j) {
            for (std::size_t x = 0; x < upright[i].size(); ++x) {
                for (std::size_t y = 0; y < upright[j].size(); ++y) {
                    Rect inA, inB;
                    if (!sharedArea(upright[i][x], upright[j][y], inA, inB)) continue;
                    cuts[i][x].push_back(inA);
                    cuts[j][y].push_back(inB);
                    joined = true;
                }
            }
        }
    }
    for (std::size_t i = 0; i < upright.size(); ++i) {
        for (std::size_t x = 0; x < upright[i].size(); ++x) {
            const SideFace& f = upright[i][x];
            std::vector<Rect> pieces{{0.0, f.length, f.low, f.high}};
            for (const Rect& cut : cuts[i][x]) {
                std::vector<Rect> next;
                for (const Rect& p : pieces) {
                    for (const Rect& q : subtractRect(p, cut)) next.push_back(q);
                }
                pieces = std::move(next);
            }
            for (const Rect& p : pieces) addRect(builder, f, p);
        }
    }

    return builder.take(floor.id + "_Walls");
}

// Builds the walls object of one floor. Touching solids are joined and the cracks the join leaves are healed; when the mesh
// is still open the walls are built again with the solids kept apart.
void makeWalls(NativeBuildContext& context, const FloorBuild& floor, const FloorMaterials* materials)
{
    bool joined = false;
    NativeMesh mesh = wallsMesh(floor, materials, true, joined);
    if (joined && !nativeweld::healTJunctions(mesh)) mesh = wallsMesh(floor, materials, false, joined);
    if (mesh.indices.empty()) return;
    context.objects.push_back(workObject(floor.id + "_Walls", "walls", floor.id, floor.id, "shell", false, std::move(mesh)));
    context.objects.back().uv = PartUv::World;
}

class WallsStep final : public NativeStep {
public:
    std::string_view id() const override { return "walls"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return 100; }

    // Raises the walls of every floor, one mesh a floor.
    Status run(NativeBuildContext& context) const override
    {
        const BuildPlan& plan = *context.input->plan;
        for (const FloorBuild& floor : plan.floors) {
            if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The build was cancelled.");
            if (floor.wallSolids.empty()) continue;
            makeWalls(context, floor, materialsOf(plan, floor.id));
            context.counts.wallSolids += static_cast<int>(floor.wallSolids.size());
        }
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<WallsStep>());

}

}

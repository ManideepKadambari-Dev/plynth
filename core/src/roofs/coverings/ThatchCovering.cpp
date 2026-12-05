#include "plynth/core/RoofCoverings.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <utility>

namespace plynth {

namespace {

constexpr std::string_view kThatchId = "thatch";

// Points on the quarter round of the eaves and verges, and round a ridge roll. Full detail, never fewer.
constexpr int kThatchRoundSegments = 8;
constexpr int kRidgeRollSegments = 4 * kThatchRoundSegments;

// Points nearer than this are one point of the covering.
constexpr double kSamePoint = 1e-4;
// How near the middle of a covering edge must lie to a fascia for the edge to be eaves or a verge.
constexpr double kOnFascia = 2e-3;
// The least angle in degrees between two faces whose ridge or hip gets a roll.
constexpr double kMinRollAngle = 20.0;
// The least the thatch reaches past the covering's edge, so its front never has no depth.
constexpr double kMinFront = 0.02;
// A ridge roll's middle lies this share of its radius below the sharp top of the thatch.
constexpr double kRollSink = 0.4;
// The longest a mitred corner of the eaves may reach, as a share of the front.
constexpr double kMaxMitre = 3.0;
// Two front edges whose directions differ by less than this (the sine of the angle) run straight on.
constexpr double kStraightOn = 1e-5;
// A front edge shorter than this, in metres, is a scrap left where the faces were cut and gets no section of its own.
constexpr double kScrapFront = 1e-3;

Vec3 plus(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 minus(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 times(Vec3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double lengthOf(Vec3 a) { return std::sqrt(dot(a, a)); }

// The vector made one long, or zero when it has no length.
Vec3 unit(Vec3 a)
{
    const double len = lengthOf(a);
    return len > 1e-12 ? times(a, 1.0 / len) : Vec3{};
}

// The unit normal of a ring by Newell's method, toward the side it turns anticlockwise seen from.
Vec3 normalOf(const std::vector<Vec3>& ring)
{
    Vec3 n;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec3& a = ring[i];
        const Vec3& b = ring[(i + 1) % ring.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return unit(n);
}

// The distance from a point to the segment from a to b.
double distanceToSegment(Vec3 p, Vec3 a, Vec3 b)
{
    const Vec3 ab = minus(b, a);
    const double len2 = dot(ab, ab);
    double t = len2 > 1e-24 ? dot(minus(p, a), ab) / len2 : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    return lengthOf(minus(p, plus(a, times(ab, t))));
}

// The solution of a three by three system m x = b by Cramer's rule. Empty when m has no inverse.
std::optional<Vec3> solve(const double m[3][3], Vec3 b)
{
    const auto det3 = [](double a00, double a01, double a02, double a10, double a11, double a12, double a20, double a21,
                         double a22) {
        return a00 * (a11 * a22 - a12 * a21) - a01 * (a10 * a22 - a12 * a20) + a02 * (a10 * a21 - a11 * a20);
    };
    const double d = det3(m[0][0], m[0][1], m[0][2], m[1][0], m[1][1], m[1][2], m[2][0], m[2][1], m[2][2]);
    if (!(std::fabs(d) > 1e-30)) return std::nullopt;
    const double x = det3(b.x, m[0][1], m[0][2], b.y, m[1][1], m[1][2], b.z, m[2][1], m[2][2]) / d;
    const double y = det3(m[0][0], b.x, m[0][2], m[1][0], b.y, m[1][2], m[2][0], b.z, m[2][2]) / d;
    const double z = det3(m[0][0], m[0][1], b.x, m[1][0], m[1][1], b.y, m[2][0], m[2][1], b.z) / d;
    if (!(std::isfinite(x) && std::isfinite(y) && std::isfinite(z))) return std::nullopt;
    return Vec3{x, y, z};
}

// One covering face of the section, as rings of indexes into the shared points.
struct CoverFace {
    Vec3 normal;
    std::vector<std::vector<int>> rings; // the outline first, then the holes
    Vec3 middle;
};

// One use of an edge by a face, in the turning of that face's ring.
struct EdgeUse {
    int face = 0;
    int from = 0;
    int to = 0;
};

// The covering of a section as one surface: shared points, faces and how far the thatch lifts each point.
struct ThatchSurface {
    std::vector<Vec3> points;
    std::vector<CoverFace> faces;
    std::vector<std::vector<int>> facesAt; // the faces that use each point
    std::vector<Vec3> lift;                // from each point to the top of the thatch

    // The index of a point, added when no point lies within kSamePoint of it.
    int indexOf(Vec3 p)
    {
        for (std::size_t i = 0; i < points.size(); ++i) {
            if (lengthOf(minus(points[i], p)) < kSamePoint) return static_cast<int>(i);
        }
        points.push_back(p);
        return static_cast<int>(points.size() - 1);
    }

    // The top of the thatch over a point.
    Vec3 top(int point) const { return plus(points[point], lift[point]); }
};

// A ring of a face as point indexes, without points that repeat the one before.
std::vector<int> ringOf(ThatchSurface& surface, const std::vector<Vec3>& ring)
{
    std::vector<int> out;
    for (const Vec3& p : ring) {
        const int i = surface.indexOf(p);
        if (out.empty() || out.back() != i) out.push_back(i);
    }
    while (out.size() > 1 && out.front() == out.back()) out.pop_back();
    return out;
}

// The lift of the thatch at a point: the shortest move that puts it thickness above the plane of every face round
// it, mitred where faces meet. Where they cannot all be met (an apex of many uneven faces) it comes as near as it
// can; it never moves more than four times the thickness.
Vec3 liftAt(const ThatchSurface& surface, int point, double thickness)
{
    double m[3][3] = {{1e-6, 0.0, 0.0}, {0.0, 1e-6, 0.0}, {0.0, 0.0, 1e-6}};
    Vec3 b;
    Vec3 sum;
    for (const int f : surface.facesAt[point]) {
        const Vec3 n = surface.faces[f].normal;
        const double c[3] = {n.x, n.y, n.z};
        for (int r = 0; r < 3; ++r) {
            for (int k = 0; k < 3; ++k) m[r][k] += c[r] * c[k];
        }
        b = plus(b, times(n, thickness));
        sum = plus(sum, n);
    }
    const Vec3 plain = times(unit(sum), thickness);
    const std::optional<Vec3> d = solve(m, b);
    if (!d || lengthOf(*d) > 4.0 * thickness || lengthOf(*d) < 0.5 * thickness) return plain;
    return *d;
}

// The point on a face's top plane over a covering point, so every top face stays planar.
Vec3 topOnFace(const ThatchSurface& surface, int point, const CoverFace& face, double thickness)
{
    const Vec3 lift = surface.lift[point];
    return plus(surface.points[point], plus(lift, times(face.normal, thickness - dot(face.normal, lift))));
}

// The covering faces of a section gathered as one surface. Faces that do not look up are left out.
ThatchSurface surfaceOf(const std::vector<RoofFace>& faces, double thickness)
{
    ThatchSurface surface;
    for (const RoofFace& face : faces) {
        if (face.part != RoofPart::Covering || face.outline.size() < 3) continue;
        const Vec3 n = normalOf(face.outline);
        if (!(n.z > 1e-6)) continue;
        CoverFace cover;
        cover.normal = n;
        std::vector<int> outline = ringOf(surface, face.outline);
        if (outline.size() < 3) continue;
        cover.rings.push_back(std::move(outline));
        for (const std::vector<Vec3>& hole : face.holes) {
            std::vector<int> ring = ringOf(surface, hole);
            if (ring.size() >= 3) cover.rings.push_back(std::move(ring));
        }
        Vec3 middle;
        for (const Vec3& p : face.outline) middle = plus(middle, p);
        cover.middle = times(middle, 1.0 / static_cast<double>(face.outline.size()));
        surface.faces.push_back(std::move(cover));
    }
    surface.facesAt.assign(surface.points.size(), {});
    for (std::size_t f = 0; f < surface.faces.size(); ++f) {
        for (const std::vector<int>& ring : surface.faces[f].rings) {
            for (const int p : ring) {
                std::vector<int>& at = surface.facesAt[p];
                if (std::find(at.begin(), at.end(), static_cast<int>(f)) == at.end()) at.push_back(static_cast<int>(f));
            }
        }
    }
    surface.lift.resize(surface.points.size());
    for (std::size_t p = 0; p < surface.points.size(); ++p) {
        surface.lift[p] = liftAt(surface, static_cast<int>(p), thickness);
    }
    return surface;
}

// Every edge of the covering, with the faces that use it, keyed by its two points smaller first.
std::map<std::pair<int, int>, std::vector<EdgeUse>> edgesOf(const ThatchSurface& surface)
{
    std::map<std::pair<int, int>, std::vector<EdgeUse>> edges;
    for (std::size_t f = 0; f < surface.faces.size(); ++f) {
        for (const std::vector<int>& ring : surface.faces[f].rings) {
            for (std::size_t i = 0; i < ring.size(); ++i) {
                const int a = ring[i];
                const int b = ring[(i + 1) % ring.size()];
                if (a == b) continue;
                edges[{std::min(a, b), std::max(a, b)}].push_back({static_cast<int>(f), a, b});
            }
        }
    }
    return edges;
}

// Says whether a covering edge has a fascia under it, so it is eaves or a verge. An edge along the storey above or
// along a joined roof has none.
bool onFascia(Vec3 a, Vec3 b, const std::vector<std::pair<Vec3, Vec3>>& fascia)
{
    const Vec3 middle = times(plus(a, b), 0.5);
    for (const auto& [p, q] : fascia) {
        if (distanceToSegment(middle, p, q) < kOnFascia) return true;
    }
    return false;
}

// The edges of every fascia face of the section.
std::vector<std::pair<Vec3, Vec3>> fasciaEdges(const std::vector<RoofFace>& faces)
{
    std::vector<std::pair<Vec3, Vec3>> out;
    for (const RoofFace& face : faces) {
        if (face.part != RoofPart::Edge) continue;
        for (std::size_t i = 0; i < face.outline.size(); ++i) {
            out.emplace_back(face.outline[i], face.outline[(i + 1) % face.outline.size()]);
        }
    }
    return out;
}

// The way out of a face across one of its edges, in the face's plane.
Vec3 outwardOf(const ThatchSurface& surface, const EdgeUse& edge)
{
    const Vec3 along = unit(minus(surface.points[edge.to], surface.points[edge.from]));
    return unit(cross(along, surface.faces[edge.face].normal));
}

// The cross section of the thatch's rounded front at one point of the eaves: from the underside of the roof up to
// the top of the thatch, round a quarter circle of radius round, and down the front. out is the way out of the
// roof there, mitred at a corner.
std::vector<Vec3> frontSection(const ThatchSurface& surface, int point, Vec3 out, double round)
{
    const Vec3 v = surface.points[point];
    const Vec3 lift = surface.lift[point];
    const double high = lengthOf(lift);
    const Vec3 up = unit(lift);
    Vec3 across = minus(out, times(up, dot(out, up)));
    if (lengthOf(across) < 1e-9) across = out;
    const Vec3 down{0.0, 0.0, -kRoofThickness};
    const Vec3 middle = plus(v, times(up, high - round));

    std::vector<Vec3> section;
    section.push_back(plus(v, down));
    section.push_back(plus(v, lift));
    for (int k = 1; k <= kThatchRoundSegments; ++k) {
        const double a = 0.5 * std::numbers::pi * k / kThatchRoundSegments;
        section.push_back(plus(middle, plus(times(up, round * std::cos(a)), times(across, round * std::sin(a)))));
    }
    section.push_back(plus(plus(v, times(across, round)), down));
    return section;
}

// The mitred way out of the roof at a corner between two edges of the eaves.
Vec3 mitreOf(Vec3 in, Vec3 out)
{
    const Vec3 sum = plus(in, out);
    if (lengthOf(sum) < 1e-6) return in;
    const Vec3 m = unit(sum);
    const double c = dot(m, in);
    return times(m, 1.0 / std::max(c, 1.0 / kMaxMitre));
}

// Says whether one front edge runs straight on into the next on the same face, so the point between them is only a
// stop on one straight edge and needs no section of its own. A point less than kScrapFront off the line past it
// counts as a stop too: the eaves keep such points, but a roof type drops them from the outline it builds on (the
// ring of a cone), so no face turns there.
bool runsStraightOn(const ThatchSurface& surface, const EdgeUse& before, const EdgeUse& after)
{
    if (before.face != after.face) return false;
    const Vec3 a = unit(minus(surface.points[before.to], surface.points[before.from]));
    const Vec3 b = unit(minus(surface.points[after.to], surface.points[after.from]));
    if (!(dot(a, b) > 0.0)) return false;
    if (lengthOf(cross(a, b)) < kStraightOn) return true;
    return distanceToSegment(surface.points[after.from], surface.points[before.from], surface.points[after.to]) <
           kScrapFront;
}

// Says whether a front edge is so short it is only a scrap left where the faces were cut, like the tenth of a
// millimetre of eaves a cone face takes from its neighbour where a round tower's arcs meet.
bool scrapFront(const ThatchSurface& surface, const EdgeUse& edge)
{
    return lengthOf(minus(surface.points[edge.to], surface.points[edge.from])) < kScrapFront;
}

// The rounded fronts along the eaves and verges: one sweep along each run of edges that have a fascia under them,
// closed where a run goes all the way round.
std::vector<PartSweep> frontSweeps(const ThatchSurface& surface, const std::vector<EdgeUse>& fronts, double round,
                                   const std::string& slot)
{
    const std::size_t count = fronts.size();
    std::vector<std::vector<int>> from(surface.points.size());
    std::vector<std::vector<int>> to(surface.points.size());
    for (std::size_t e = 0; e < count; ++e) {
        from[fronts[e].from].push_back(static_cast<int>(e));
        to[fronts[e].to].push_back(static_cast<int>(e));
    }
    // An edge goes on into the one edge that starts where it ends, when no other edge meets that point.
    std::vector<int> next(count, -1);
    std::vector<int> previous(count, -1);
    for (std::size_t e = 0; e < count; ++e) {
        const int end = fronts[e].to;
        if (from[end].size() == 1 && to[end].size() == 1) {
            next[e] = from[end][0];
            previous[from[end][0]] = static_cast<int>(e);
        }
    }

    std::vector<PartSweep> sweeps;
    std::vector<char> used(count, 0);
    const auto run = [&](int first) {
        std::vector<int> edges;
        int e = first;
        while (e >= 0 && !used[e]) {
            used[e] = 1;
            edges.push_back(e);
            e = next[e];
        }
        const bool closed = e == first && edges.size() >= 3;
        // Scraps are left out, so the edges on either side of one meet in a single mitred section. An open run
        // keeps its first edge, where its front starts.
        std::vector<int> kept;
        for (std::size_t k = 0; k < edges.size(); ++k) {
            if ((k > 0 || closed) && scrapFront(surface, fronts[edges[k]])) continue;
            kept.push_back(edges[k]);
        }
        PartSweep sweep;
        sweep.slot = slot;
        sweep.sweep.closed = closed;
        for (std::size_t k = 0; k < kept.size(); ++k) {
            const EdgeUse& edge = fronts[kept[k]];
            const EdgeUse* before = k > 0 ? &fronts[kept[k - 1]] : closed ? &fronts[kept.back()] : nullptr;
            if (before && runsStraightOn(surface, *before, edge)) continue;
            const Vec3 out = outwardOf(surface, edge);
            const Vec3 at = before ? mitreOf(outwardOf(surface, *before), out) : out;
            sweep.sweep.sections.push_back(frontSection(surface, edge.from, at, round));
        }
        if (!closed && !kept.empty()) {
            const EdgeUse& last = fronts[edges.back()];
            const Vec3 out = outwardOf(surface, fronts[kept.back()]);
            sweep.sweep.sections.push_back(frontSection(surface, last.to, out, round));
        }
        if (sweep.sweep.sections.size() >= 2) sweeps.push_back(std::move(sweep));
    };
    for (std::size_t e = 0; e < count; ++e) {
        if (!used[e] && previous[e] < 0) run(static_cast<int>(e));
    }
    for (std::size_t e = 0; e < count; ++e) {
        if (!used[e]) run(static_cast<int>(e));
    }
    return sweeps;
}

// A round roll along a ridge or hip from point a to point b, sunk a little into the sharp top of the thatch.
PartSweep ridgeRoll(const ThatchSurface& surface, const EdgeUse& edge, Vec3 otherNormal, double radius,
                    const std::string& slot)
{
    const Vec3 up = unit(plus(surface.faces[edge.face].normal, otherNormal));
    const Vec3 along = unit(minus(surface.points[edge.to], surface.points[edge.from]));
    const Vec3 side = unit(cross(along, up));
    PartSweep sweep;
    sweep.slot = slot;
    for (const int point : {edge.from, edge.to}) {
        const Vec3 middle = minus(surface.top(point), times(up, kRollSink * radius));
        std::vector<Vec3> ring;
        for (int k = 0; k < kRidgeRollSegments; ++k) {
            const double a = 2.0 * std::numbers::pi * k / kRidgeRollSegments;
            ring.push_back(plus(middle, plus(times(up, radius * std::cos(a)), times(side, radius * std::sin(a)))));
        }
        sweep.sweep.sections.push_back(std::move(ring));
    }
    return sweep;
}

// Thatch (issue 143): a thick covering with rounded eaves, verges and ridges, on every roof type. It replaces the
// type's plain covering and fascia; the underside and the gable fills stay. The thatch is one part per section:
// the covering faces lifted thickness along their normals and mitred where they meet, a rounded front along every
// edge that had a fascia (radius rounding, at least kMinFront, from the roof's underside to the top), and a round
// roll of radius rounding along every ridge and hip where the faces meet at kMinRollAngle or more. It has its own
// slot, Thatch, with the covering's material (the neutral roof look when it has none), and a collision hull over each
// covering face; the roof itself keeps its collision from its underside (Collision.cpp).
class ThatchCovering final : public RoofCoveringType {
public:
    std::string_view id() const override { return kThatchId; }
    std::string_view name() const override { return "Thatch"; }
    int sortKey() const override { return 10; }

    // The faces less the covering and fascia, which the thatch replaces.
    std::vector<RoofFace> covering(const RoofInput& input, const std::vector<RoofFace>& faces) const override
    {
        (void)input;
        std::vector<RoofFace> out;
        for (const RoofFace& face : faces) {
            if (face.part == RoofPart::Covering || face.part == RoofPart::Edge) continue;
            out.push_back(face);
        }
        return out;
    }

    // The thatch over the covering faces as the type built them.
    std::vector<BuildPart> parts(const RoofInput& input, const std::vector<RoofFace>& faces,
                                 const std::string& object) const override
    {
        if (!input.settings.covering) return {};
        const RoofCovering& covering = *input.settings.covering;
        const double thickness = covering.thickness;
        if (!(thickness > 0.0)) return {};
        const double rounding = std::clamp(covering.rounding, 0.0, thickness);
        const std::string slot = partSlot("Thatch", "Thatch", covering.material).slot;

        const ThatchSurface surface = surfaceOf(faces, thickness);
        if (surface.faces.empty()) return {};

        BuildPart part;
        part.object = object;
        part.kind = "roof_" + std::string(kThatchId);
        part.bevel = false;
        part.uv = PartUv::World;

        for (const CoverFace& face : surface.faces) {
            PartFace top;
            top.slot = slot;
            for (std::size_t r = 0; r < face.rings.size(); ++r) {
                std::vector<Vec3> ring;
                for (const int p : face.rings[r]) ring.push_back(topOnFace(surface, p, face, thickness));
                if (r == 0) {
                    top.outline = std::move(ring);
                } else {
                    top.holes.push_back(std::move(ring));
                }
            }
            part.faces.push_back(std::move(top));

            // Collision: the hull of the covering face and the top over it.
            std::vector<Vec3> hull;
            for (const int p : face.rings.front()) hull.push_back(surface.points[p]);
            for (const int p : face.rings.front()) hull.push_back(topOnFace(surface, p, face, thickness));
            part.hulls.push_back(std::move(hull));
        }

        const std::vector<std::pair<Vec3, Vec3>> fascia = fasciaEdges(faces);
        const double minRollCos = std::cos(kMinRollAngle * std::numbers::pi / 180.0);
        std::vector<EdgeUse> fronts;
        for (const auto& [key, uses] : edgesOf(surface)) {
            if (uses.size() == 1) {
                const EdgeUse& edge = uses.front();
                if (onFascia(surface.points[edge.from], surface.points[edge.to], fascia)) fronts.push_back(edge);
                continue;
            }
            if (uses.size() != 2 || uses[0].face == uses[1].face || rounding < kMinFront) continue;
            const CoverFace& a = surface.faces[uses[0].face];
            const CoverFace& b = surface.faces[uses[1].face];
            if (dot(a.normal, b.normal) > minRollCos) continue;
            // A ridge or hip: the other face falls away below this face's plane.
            if (dot(a.normal, minus(b.middle, surface.points[uses[0].from])) >= -1e-6) continue;
            part.sweeps.push_back(ridgeRoll(surface, uses[0], b.normal, rounding, slot));
        }
        for (PartSweep& sweep : frontSweeps(surface, fronts, std::max(rounding, kMinFront), slot)) {
            part.sweeps.push_back(std::move(sweep));
        }
        return {part};
    }
};

const RoofCoveringTypeRegistrar registrar(std::make_unique<ThatchCovering>());

}

}

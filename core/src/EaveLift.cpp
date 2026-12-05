#include "plynth/core/EaveLift.h"

#include "plynth/core/Collision.h"
#include "plynth/core/Geometry.h"

#include "roofs/EaveField.h"
#include "roofs/RoofParts.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <utility>

namespace plynth {

namespace eaves {

namespace {

// A turn sharper than this between two eaves edges is a corner that lifts; gentler turns, such as those of a round
// room's many short edges, do not.
constexpr double kMinCornerTurn = 30.0 * std::numbers::pi / 180.0;
// How far into the roof the slope of an eaves edge is read, in metres.
constexpr double kProbe = 0.02;
// A covering that falls outward by at least this share of its steepest slope makes its edge an eave.
constexpr double kEaveFall = 0.2;
// How far the lift fades in past the overhang, in metres.
constexpr double kFadeBeyondOverhang = 1.0;

double dot(Vec2 a, Vec2 b)
{
    return a.x * b.x + a.y * b.y;
}

double square(double v)
{
    return v * v;
}

}

// Reads the eaves edges, keeps those that are eaves (the covering falls away from them) and marks the corners
// where they lift.
EaveField::EaveField(const RoofInput& input, const std::vector<RoofFace>& faces)
{
    const RoofSettings& settings = input.settings;
    if (!(settings.eaveLift > 1e-9)) return;
    // The type the section is built with: floorRoofs builds the fallback when the chosen type does not fit, and a
    // section that falls back to a type without the lift keeps its eaves.
    const RoofType* type = findRoofType(settings.type);
    if (type && !type->fits(input).ok()) type = findRoofType(type->fallback());
    if (!type || !type->usesEaveLift()) return;
    lift_ = settings.eaveLift;
    fade_ = std::max(0.0, settings.overhang) + kFadeBeyondOverhang;
    const double share = std::clamp(settings.eaveCurve, kMinEaveCurve, kMaxEaveCurve);
    const std::vector<FacePlane> covering = planesOf(faces, RoofPart::Covering);

    for (const WorldPolygon& polygon : input.eaves) {
        std::vector<const std::vector<Vec2>*> rings{&polygon.outline};
        for (const std::vector<Vec2>& hole : polygon.holes) rings.push_back(&hole);
        for (std::size_t r = 0; r < rings.size(); ++r) {
            const std::vector<Vec2>& ring = *rings[r];
            const std::size_t n = ring.size();
            if (n < 3) continue;
            // Outlines turn anticlockwise and holes clockwise, so the roof lies to the left of every edge.
            const double area = signedArea(ring);
            const double side = (area > 0.0) == (r == 0) ? 1.0 : -1.0;

            std::vector<Edge> ringEdges(n);
            std::vector<bool> valid(n, false);
            std::vector<bool> eave(n, false);
            for (std::size_t i = 0; i < n; ++i) {
                const Vec2 a = ring[i];
                const Vec2 b = ring[(i + 1) % n];
                const double length = std::hypot(b.x - a.x, b.y - a.y);
                if (!(length > 1e-9)) continue;
                Edge& e = ringEdges[i];
                e.a = a;
                e.along = {(b.x - a.x) / length, (b.y - a.y) / length};
                e.in = {-e.along.y * side, e.along.x * side};
                e.length = length;
                e.curve = share * length;
                valid[i] = true;
                const Vec2 probe{(a.x + b.x) / 2.0 + e.in.x * kProbe, (a.y + b.y) / 2.0 + e.in.y * kProbe};
                if (const FacePlane* plane = planeAt(covering, probe)) {
                    const double steepest = std::hypot(plane->gx, plane->gy);
                    const double outward = -(plane->gx * e.in.x + plane->gy * e.in.y);
                    eave[i] = steepest > 1e-6 && outward < -kEaveFall * steepest;
                }
            }
            for (std::size_t i = 0; i < n; ++i) {
                if (!valid[i]) continue;
                std::size_t before = (i + n - 1) % n;
                while (before != i && !valid[before]) before = (before + n - 1) % n;
                std::size_t after = (i + 1) % n;
                while (after != i && !valid[after]) after = (after + 1) % n;
                Edge& e = ringEdges[i];
                e.inBefore = ringEdges[before].in;
                e.inAfter = ringEdges[after].in;
                const auto corner = [side](const Edge& from, const Edge& to) {
                    const double cross = (from.along.x * to.along.y - from.along.y * to.along.x) * side;
                    const double turn = std::atan2(std::fabs(cross), dot(from.along, to.along));
                    return cross > 0.0 && turn >= kMinCornerTurn;
                };
                e.liftA = eave[i] && corner(ringEdges[before], e);
                e.liftB = eave[i] && corner(e, ringEdges[after]);
                if (e.liftA || e.liftB) edges_.push_back(e);
            }
        }
    }
}

// The lift at a point: for each lifting edge, full at a corner and easing to nothing curve metres along the edge,
// and easing to nothing fade metres in from the edge; the most any edge gives.
double EaveField::at(Vec2 p) const
{
    double best = 0.0;
    for (const Edge& e : edges_) {
        const Vec2 v{p.x - e.a.x, p.y - e.a.y};
        const double w = dot(v, e.in);
        if (w < -1e-9 || w > fade_) continue;
        const double s = dot(v, e.along);
        const double fromB = e.length - s;
        double f = 0.0;
        if (e.liftA) {
            if (s < 0.0) {
                // Past the corner only on this edge's side of the line halving the corner.
                if (dot(v, e.inBefore) >= w) f = 1.0;
            } else if (s < e.curve) {
                f = std::max(f, square((e.curve - s) / e.curve));
            }
        }
        if (e.liftB) {
            if (fromB < 0.0) {
                const Vec2 vb{p.x - (e.a.x + e.along.x * e.length), p.y - (e.a.y + e.along.y * e.length)};
                if (dot(vb, e.inAfter) >= w) f = 1.0;
            } else if (fromB < e.curve) {
                f = std::max(f, square((e.curve - fromB) / e.curve));
            }
        }
        if (f <= 0.0) continue;
        best = std::max(best, f * square(1.0 - std::max(0.0, w) / fade_));
    }
    return lift_ * best;
}

// Says whether a cell's corners or middle rise, remembering the answer.
bool EaveField::cellActive(std::int64_t i, std::int64_t j) const
{
    const auto key = std::make_pair(i, j);
    if (const auto found = cells_.find(key); found != cells_.end()) return found->second;
    const double x = static_cast<double>(i) * kEaveGrid;
    const double y = static_cast<double>(j) * kEaveGrid;
    bool active = false;
    for (const Vec2 p : {Vec2{x, y}, Vec2{x + kEaveGrid, y}, Vec2{x, y + kEaveGrid}, Vec2{x + kEaveGrid, y + kEaveGrid},
                         Vec2{x + kEaveGrid / 2.0, y + kEaveGrid / 2.0}}) {
        if (at(p) > 0.0) {
            active = true;
            break;
        }
    }
    cells_.emplace(key, active);
    return active;
}

}

namespace {

using eaves::EaveField;
using eaves::kEaveGrid;

// The grid cell a coordinate falls in.
std::int64_t cellOf(double v)
{
    return static_cast<std::int64_t>(std::floor(v / kEaveGrid));
}

// The points where grid lines cross the edge from a to b, strictly between its ends, in order from a. A crossing
// is kept only when a cell beside it is cut, so the edge is split just where a lifted face beside it is.
std::vector<Vec3> crossings(const Vec3& a, const Vec3& b, const EaveField& field)
{
    std::vector<std::pair<double, Vec3>> found;
    const auto add = [&](bool alongX, std::int64_t k) {
        const double line = static_cast<double>(k) * kEaveGrid;
        const double from = alongX ? a.x : a.y;
        const double to = alongX ? b.x : b.y;
        if (std::fabs(to - from) < 1e-12) return;
        const double t = (line - from) / (to - from);
        if (!(t > 1e-9 && t < 1.0 - 1e-9)) return;
        const Vec3 p{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
        const bool cut = alongX ? field.cellActive(k - 1, cellOf(p.y)) || field.cellActive(k, cellOf(p.y))
                                : field.cellActive(cellOf(p.x), k - 1) || field.cellActive(cellOf(p.x), k);
        if (cut) found.emplace_back(t, p);
    };
    for (std::int64_t k = cellOf(std::min(a.x, b.x)); k <= cellOf(std::max(a.x, b.x)) + 1; ++k) add(true, k);
    for (std::int64_t k = cellOf(std::min(a.y, b.y)); k <= cellOf(std::max(a.y, b.y)) + 1; ++k) add(false, k);
    std::sort(found.begin(), found.end(), [](const auto& l, const auto& r) { return l.first < r.first; });
    std::vector<Vec3> out;
    for (const auto& [t, p] : found) {
        if (!out.empty() && std::hypot(out.back().x - p.x, out.back().y - p.y) < 1e-9) continue;
        out.push_back(p);
    }
    return out;
}

// A ring with the crossings of every edge put in and every point raised by the lift; points on the roof's base
// stay where they are when keepBase is set.
std::vector<Vec3> liftedRing(const std::vector<Vec3>& ring, const EaveField& field, bool keepBase, double base)
{
    std::vector<Vec3> out;
    const auto raise = [&](Vec3 p) {
        if (!(keepBase && std::fabs(p.z - base) < 1e-6)) p.z += field.at({p.x, p.y});
        return p;
    };
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec3& a = ring[i];
        const Vec3& b = ring[(i + 1) % ring.size()];
        out.push_back(raise(a));
        for (const Vec3& p : crossings(a, b, field)) out.push_back(raise(p));
    }
    return out;
}

// An upright face with its points raised. It stays in its own upright plane. A gable fill keeps its foot on the base.
RoofFace liftedUpright(const RoofFace& face, const EaveField& field, double base)
{
    const bool keepBase = face.part == RoofPart::Gable;
    RoofFace out;
    out.part = face.part;
    out.outline = liftedRing(face.outline, field, keepBase, base);
    for (const std::vector<Vec3>& hole : face.holes) out.holes.push_back(liftedRing(hole, field, keepBase, base));
    return out;
}

// Twice the signed area of the triangle a, b, c.
double twiceArea(Vec2 a, Vec2 b, Vec2 c)
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

// Says whether p lies inside or on the triangle a, b, c (anticlockwise) and is none of its corners.
bool insideTriangle(Vec2 p, Vec2 a, Vec2 b, Vec2 c)
{
    if (p == a || p == b || p == c) return false;
    return twiceArea(a, b, p) >= 0.0 && twiceArea(b, c, p) >= 0.0 && twiceArea(c, a, p) >= 0.0;
}

// Triangles covering a simple anticlockwise ring with no point added on its sides. A convex ring is fanned from its
// middle, so points in line along a side keep their own triangles; other rings are cut ear by ear.
std::vector<std::array<Vec2, 3>> triangles(const std::vector<Vec2>& ring)
{
    std::vector<std::array<Vec2, 3>> out;
    const std::size_t n = ring.size();
    if (n < 3) return out;
    if (n == 3) {
        out.push_back({ring[0], ring[1], ring[2]});
        return out;
    }
    if (isConvexRing(ring)) {
        Vec2 middle{0.0, 0.0};
        for (const Vec2& p : ring) {
            middle.x += p.x / static_cast<double>(n);
            middle.y += p.y / static_cast<double>(n);
        }
        for (std::size_t i = 0; i < n; ++i) {
            const Vec2& a = ring[i];
            const Vec2& b = ring[(i + 1) % n];
            if (std::fabs(twiceArea(middle, a, b)) > 1e-14) out.push_back({middle, a, b});
        }
        return out;
    }
    std::vector<Vec2> left = ring;
    while (left.size() > 3) {
        bool cut = false;
        for (std::size_t i = 0; i < left.size(); ++i) {
            const Vec2 a = left[(i + left.size() - 1) % left.size()];
            const Vec2 b = left[i];
            const Vec2 c = left[(i + 1) % left.size()];
            if (twiceArea(a, b, c) <= 1e-14) continue;
            bool clear = true;
            for (const Vec2& p : left) {
                if (insideTriangle(p, a, b, c)) {
                    clear = false;
                    break;
                }
            }
            if (!clear) continue;
            out.push_back({a, b, c});
            left.erase(left.begin() + static_cast<std::ptrdiff_t>(i));
            cut = true;
            break;
        }
        if (!cut) break;
    }
    for (std::size_t i = 1; i + 1 < left.size(); ++i) {
        if (std::fabs(twiceArea(left[0], left[i], left[i + 1])) > 1e-14) out.push_back({left[0], left[i], left[i + 1]});
    }
    return out;
}

// A ring of plan points on the face's plane, raised by the lift when lifted is set, turned to look down when up is
// not set.
std::vector<Vec3> ringOnPlane(const std::vector<Vec2>& ring, const eaves::FacePlane& plane, const EaveField& field,
                              bool lifted, bool up)
{
    std::vector<Vec3> out;
    for (const Vec2& p : ring) out.push_back({p.x, p.y, plane.height(p) + (lifted ? field.at(p) : 0.0)});
    if (!up) std::reverse(out.begin(), out.end());
    return out;
}

// A sloped face cut where it is lifted: lifted triangles inside every cut grid cell, and the rest of the face whole
// and where it was.
void liftSloped(const RoofFace& face, const EaveField& field, std::vector<RoofFace>& out)
{
    const std::optional<eaves::FacePlane> plane = eaves::facePlane(face);
    if (!plane) {
        out.push_back(face);
        return;
    }
    const bool up = eaves::turningOf(face.outline).z > 0.0;
    WorldPolygon seen;
    seen.outline = plane->rings.front();
    for (std::size_t r = 1; r < plane->rings.size(); ++r) seen.holes.push_back(plane->rings[r]);
    if (!up) {
        std::reverse(seen.outline.begin(), seen.outline.end());
        for (std::vector<Vec2>& hole : seen.holes) std::reverse(hole.begin(), hole.end());
    }

    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    for (const Vec2& p : seen.outline) {
        x0 = std::min(x0, p.x);
        x1 = std::max(x1, p.x);
        y0 = std::min(y0, p.y);
        y1 = std::max(y1, p.y);
    }
    std::vector<WorldPolygon> cells;
    for (std::int64_t i = cellOf(x0); i <= cellOf(x1); ++i) {
        for (std::int64_t j = cellOf(y0); j <= cellOf(y1); ++j) {
            if (!field.cellActive(i, j)) continue;
            const double cx = static_cast<double>(i) * kEaveGrid;
            const double cy = static_cast<double>(j) * kEaveGrid;
            WorldPolygon cell;
            cell.outline = {{cx, cy}, {cx + kEaveGrid, cy}, {cx + kEaveGrid, cy + kEaveGrid}, {cx, cy + kEaveGrid}};
            cells.push_back(std::move(cell));
        }
    }
    if (cells.empty()) {
        out.push_back(face);
        return;
    }

    const auto addPiece = [&](const WorldPolygon& piece, bool lifted) {
        RoofFace f;
        f.part = face.part;
        f.outline = ringOnPlane(piece.outline, *plane, field, lifted, up);
        for (const std::vector<Vec2>& hole : piece.holes) f.holes.push_back(ringOnPlane(hole, *plane, field, lifted, up));
        out.push_back(std::move(f));
    };
    const auto addTriangles = [&](const std::vector<Vec2>& ring) {
        for (const std::array<Vec2, 3>& t : triangles(ring)) {
            WorldPolygon piece;
            piece.outline = {t[0], t[1], t[2]};
            addPiece(piece, true);
        }
    };
    for (const WorldPolygon& cell : cells) {
        for (const WorldPolygon& piece : roofparts::clippedTo({seen}, {cell})) {
            if (piece.holes.empty()) {
                addTriangles(piece.outline);
                continue;
            }
            for (const std::vector<Vec2>& convex : convexPieces(piece)) addTriangles(convex);
        }
    }
    for (const WorldPolygon& rest : roofparts::without({seen}, cells)) addPiece(rest, false);
}

// Upright faces along the section's outline under lifted eaves, from the base up to the lifted underside, so no gap
// opens between the walls and the roof where it rises. None where a gable fill stands already.
void fillUnderLift(const RoofInput& input, const std::vector<RoofFace>& faces, const EaveField& field,
                   std::vector<RoofFace>& out)
{
    const std::vector<eaves::FacePlane> underside = eaves::planesOf(faces, RoofPart::Underside);
    std::vector<std::pair<Vec2, Vec2>> gables;
    for (const RoofFace& face : faces) {
        if (face.part != RoofPart::Gable || face.outline.size() < 2) continue;
        const Vec2 a{face.outline[0].x, face.outline[0].y};
        Vec2 b = a;
        double longest = 0.0;
        for (const Vec3& p : face.outline) {
            const double d = std::hypot(p.x - a.x, p.y - a.y);
            if (d > longest) {
                longest = d;
                b = {p.x, p.y};
            }
        }
        if (longest > 1e-6) gables.emplace_back(a, b);
    }
    const auto alongGable = [&gables](Vec2 p, Vec2 q) {
        const Vec2 m{(p.x + q.x) / 2.0, (p.y + q.y) / 2.0};
        for (const auto& [a, b] : gables) {
            const double len = std::hypot(b.x - a.x, b.y - a.y);
            const double off = std::fabs((b.x - a.x) * (m.y - a.y) - (b.y - a.y) * (m.x - a.x)) / len;
            const double t = ((m.x - a.x) * (b.x - a.x) + (m.y - a.y) * (b.y - a.y)) / (len * len);
            if (off < 1e-4 && t > -1e-6 && t < 1.0 + 1e-6) return true;
        }
        return false;
    };
    const auto top = [&](Vec2 p) -> std::optional<double> {
        const eaves::FacePlane* plane = eaves::planeAt(underside, p);
        if (!plane) return std::nullopt;
        return plane->height(p) + field.at(p);
    };
    const double base = input.base;

    std::vector<const std::vector<Vec2>*> rings{&input.section.outline};
    for (const std::vector<Vec2>& hole : input.section.holes) rings.push_back(&hole);
    for (const std::vector<Vec2>* ring : rings) {
        const std::size_t n = ring->size();
        for (std::size_t i = 0; i < n; ++i) {
            for (const auto& [p, q] : roofparts::freeParts((*ring)[i], (*ring)[(i + 1) % n], input.above)) {
                if (std::hypot(q.x - p.x, q.y - p.y) < 1e-6 || alongGable(p, q)) continue;
                std::vector<Vec3> points{{p.x, p.y, 0.0}};
                for (const Vec3& c : crossings({p.x, p.y, 0.0}, {q.x, q.y, 0.0}, field)) points.push_back(c);
                points.push_back({q.x, q.y, 0.0});
                for (std::size_t k = 0; k + 1 < points.size(); ++k) {
                    const Vec2 a{points[k].x, points[k].y};
                    const Vec2 b{points[k + 1].x, points[k + 1].y};
                    const std::optional<double> ta = top(a);
                    const std::optional<double> tb = top(b);
                    if (!ta || !tb) continue;
                    const double ga = *ta - base;
                    const double gb = *tb - base;
                    if (ga <= 1e-4 && gb <= 1e-4) continue;
                    if (ga > 1e-4 && gb > 1e-4) {
                        out.push_back(roofparts::wallFace(a, b, base, base, *ta, *tb, RoofPart::Gable));
                        continue;
                    }
                    const double t = ga / (ga - gb);
                    const Vec2 m{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
                    RoofFace fill;
                    fill.part = RoofPart::Gable;
                    if (ga > 1e-4) {
                        fill.outline = {{a.x, a.y, base}, {m.x, m.y, base}, {a.x, a.y, *ta}};
                    } else {
                        fill.outline = {{m.x, m.y, base}, {b.x, b.y, base}, {b.x, b.y, *tb}};
                    }
                    out.push_back(std::move(fill));
                }
            }
        }
    }
}

}

// Checks the eave lift and curve.
Status checkEaveLift(const RoofSettings& settings, const std::string& path)
{
    const auto where = [&path](const char* key) { return path.empty() ? std::string() : path + "/" + key; };
    if (!std::isfinite(settings.eaveLift) || settings.eaveLift < 0.0 || settings.eaveLift > kMaxEaveLift + 1e-9) {
        return fail(ErrorCode::InvalidValue, "The eave lift must be from 0 to 1.5 metres.", where("eave_lift"));
    }
    if (!std::isfinite(settings.eaveCurve) || settings.eaveCurve < kMinEaveCurve - 1e-9 ||
        settings.eaveCurve > kMaxEaveCurve + 1e-9) {
        return fail(ErrorCode::InvalidValue, "The eave curve must be from 0.1 to 0.5.", where("eave_curve"));
    }
    return {};
}

// Lifts the eaves of a section: sloped faces are cut into small flat triangles where they rise, upright faces get
// the same points along their edges and rise with them, and the gap the lift opens over the walls is filled.
std::vector<RoofFace> applyEaveLift(const RoofInput& input, std::vector<RoofFace> faces)
{
    const EaveField field(input, faces);
    if (field.empty()) return faces;
    std::vector<RoofFace> out;
    out.reserve(faces.size());
    for (const RoofFace& face : faces) {
        if (eaves::isUpright(face)) {
            out.push_back(liftedUpright(face, field, input.base));
        } else {
            liftSloped(face, field, out);
        }
    }
    fillUnderLift(input, faces, field, out);
    return out;
}

}

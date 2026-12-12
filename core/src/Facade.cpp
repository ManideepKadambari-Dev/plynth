#include "plynth/core/Facade.h"

#include "ClipperInclude.h"
#include "commands/CommandSupport.h"

#include "plynth/core/Materials.h"
#include "plynth/core/OpeningShapes.h"
#include "plynth/core/Openings.h"
#include "plynth/core/WallGeometry.h"
#include "plynth/core/WallSlope.h"
#include "plynth/core/catalog/MaterialCatalog.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <mutex>
#include <numbers>
#include <utility>

namespace plynth {

namespace {

struct FillRegistry {
    std::mutex mutex;
    std::vector<std::unique_ptr<OpeningFill>> fills;
};

// The one fill registry, made on first use so registrars in any file can use it while the program starts.
FillRegistry& fillRegistry()
{
    static FillRegistry instance;
    return instance;
}

// Says whether an id is a lower case name: a letter, then letters, digits or "_".
bool isLowerName(std::string_view id)
{
    if (id.empty() || !(id[0] >= 'a' && id[0] <= 'z')) return false;
    return std::all_of(id.begin(), id.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

// Writes a length in metres with two decimals for a message.
std::string metres(double value)
{
    char text[32];
    std::snprintf(text, sizeof text, "%.2f m", value);
    return text;
}

// The sum of two plan vectors.
Vec2 add(Vec2 a, Vec2 b)
{
    return {a.x + b.x, a.y + b.y};
}

// A plan vector made k times as long.
Vec2 scaled(Vec2 a, double k)
{
    return {a.x * k, a.y * k};
}

// The dot product of two plan vectors.
double dot(Vec2 a, Vec2 b)
{
    return a.x * b.x + a.y * b.y;
}

// The difference of two points in space.
Vec3 sub3(const Vec3& a, const Vec3& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

// The dot product of two vectors in space.
double dot3(const Vec3& a, const Vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// The direction a ring of points in space faces, by Newell's rule, not made unit length.
Vec3 ringNormal(const std::vector<Vec3>& ring)
{
    Vec3 n;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec3& a = ring[i];
        const Vec3& b = ring[(i + 1) % ring.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

// Turns a ring round when it does not face the way wanted.
void faceWay(std::vector<Vec3>& ring, const Vec3& wanted)
{
    if (dot3(ringNormal(ring), wanted) < 0.0) std::reverse(ring.begin(), ring.end());
}

// The wording for the fill an opening type gets of its own.
std::string ownFillName(OpeningType type)
{
    if (type == OpeningType::Door) return "a hinged door";
    if (type == OpeningType::Window) return "a framed window";
    return "no fill";
}

// Says whether an opening may be one half of corner glass: a corner glass fill or a window with corner set, the
// rectangle shape, no frame, and fitting its wall.
bool cornerReady(const Floor& floor, const Opening& opening)
{
    if (opening.corner) {
        if (opening.type != OpeningType::Window) return false;
    } else {
        const std::optional<std::string> fill = openingFill(opening);
        const OpeningFill* entry = fill ? findOpeningFill(*fill) : nullptr;
        if (!entry || !entry->cornerGlass()) return false;
    }
    if (opening.shape != kRectangleShapeId) return false;
    if (opening.frame && !opening.frame->empty()) return false;
    return checkOpeningFit(floor, opening).ok();
}

// The jamb of an opening at one end of its wall: how far it is from that end along the wall.
double jambDistance(const Opening& opening, double length, bool atStart)
{
    return atStart ? opening.offset - opening.width / 2.0 : length - (opening.offset + opening.width / 2.0);
}

// A corner where exactly two straight walls meet, seen from one of them.
struct CornerWalls {
    const Point* point = nullptr;
    const Wall* other = nullptr;
    bool otherStarts = false; // the other wall starts at the point
    double angle = 0.0;       // between the two walls, in radians
    double ownLength = 0.0;
    double otherLength = 0.0;
};

// The corner at one end of a wall, when that point joins exactly two straight walls, is not rounded and the
// walls meet at 30 to 150 degrees.
std::optional<CornerWalls> cornerWalls(const Floor& floor, const Wall& wall, bool atStart)
{
    const Id& pointId = atStart ? wall.from : wall.to;
    CornerWalls out;
    out.point = findPoint(floor, pointId);
    if (!out.point) return std::nullopt;
    int count = 0;
    for (const Wall& w : floor.walls) {
        if (w.from != pointId && w.to != pointId) continue;
        ++count;
        if (w.id != wall.id) out.other = &w;
    }
    if (count != 2 || !out.other) return std::nullopt;
    const WallCurve own = wallCurve(floor, wall);
    const WallCurve other = wallCurve(floor, *out.other);
    if (!own.valid || !other.valid || own.curved || other.curved) return std::nullopt;
    if (cornerRounding(floor, *out.point).rounded) return std::nullopt;
    out.otherStarts = out.other->from == pointId;
    Vec2 ownWay = tangentAlong(own, 0.0);
    if (!atStart) ownWay = scaled(ownWay, -1.0);
    Vec2 otherWay = tangentAlong(other, 0.0);
    if (!out.otherStarts) otherWay = scaled(otherWay, -1.0);
    out.angle = std::acos(std::clamp(dot(ownWay, otherWay), -1.0, 1.0));
    const double low = std::numbers::pi / 6.0;
    if (out.angle < low - 1e-9 || out.angle > std::numbers::pi - low + 1e-9) return std::nullopt;
    out.ownLength = own.length;
    out.otherLength = other.length;
    return out;
}

// The opening of a wall nearest one of its ends that may be corner glass there, within reach of the end. A
// given opening counts in place of the floor's opening with its id. Null when there is none.
const Opening* nearestReady(const Floor& floor, const Wall& wall, bool atStart, double length, double reach,
                            const Opening* given)
{
    const Opening* best = nullptr;
    double bestDistance = 0.0;
    const auto consider = [&](const Opening& o) {
        if (o.wall != wall.id || !cornerReady(floor, o)) return;
        const double d = jambDistance(o, length, atStart);
        if (d > reach + 1e-6) return;
        if (!best || d < bestDistance - 1e-9 || (std::fabs(d - bestDistance) <= 1e-9 && o.id < best->id)) {
            best = &o;
            bestDistance = d;
        }
    };
    for (const Opening& o : floor.openings) {
        if (given && o.id == given->id) continue;
        consider(o);
    }
    if (given) consider(*given);
    return best;
}

// Two openings that would be corner glass, before their sills and heights are compared.
struct CornerPair {
    const Opening* partner = nullptr;
    Id point;
    double u = 0.0;
    double reach = 0.0;
    bool matching = false;
};

// Finds the opening an opening would meet as corner glass at one of its jambs.
std::optional<CornerPair> cornerPair(const Floor& floor, const Opening& opening, HingeEnd end)
{
    const Wall* wall = findWall(floor, opening.wall);
    if (!wall || !cornerReady(floor, opening)) return std::nullopt;
    const bool atStart = end == HingeEnd::Start;
    const std::optional<CornerWalls> corner = cornerWalls(floor, *wall, atStart);
    if (!corner) return std::nullopt;
    const Wall& other = *corner->other;
    const Opening* own = nearestReady(floor, *wall, atStart, corner->ownLength, other.thickness / 2.0 + wall->thickness, &opening);
    if (!own || own->id != opening.id) return std::nullopt;
    const Opening* partner = nearestReady(floor, other, corner->otherStarts, corner->otherLength,
                                          wall->thickness / 2.0 + other.thickness, nullptr);
    if (!partner) return std::nullopt;

    CornerPair pair;
    pair.partner = partner;
    pair.point = corner->point->id;
    pair.u = atStart ? -opening.offset : corner->ownLength - opening.offset;
    const double s = std::sin(corner->angle);
    const double c = std::fabs(std::cos(corner->angle));
    pair.reach = (other.thickness / 2.0 + wall->thickness / 2.0 * c) / s + kBuildCutMargin;
    pair.matching = std::fabs(opening.sill - partner->sill) <= kCornerGlassTolerance + 1e-12 &&
                    std::fabs(opening.height - partner->height) <= kCornerGlassTolerance + 1e-12;
    return pair;
}

// A problem found before Blender starts.
BuildProblem facadeProblem(std::string code, std::string message, const Id& floor, const Id& object)
{
    BuildProblem p;
    p.code = std::move(code);
    p.severity = BuildSeverity::Warning;
    p.message = std::move(message);
    p.floor = floor;
    p.object = object;
    p.step = std::string(kCheckStep);
    return p;
}

// A list of points as a Clipper path.
Clipper2Lib::PathD toPath(const std::vector<Vec2>& points)
{
    Clipper2Lib::PathD path;
    path.reserve(points.size());
    for (const Vec2& p : points) path.emplace_back(p.x, p.y);
    return path;
}

// A Clipper path as a list of points, without points that repeat the one before.
std::vector<Vec2> fromPath(const Clipper2Lib::PathD& path)
{
    std::vector<Vec2> points;
    for (const Clipper2Lib::PointD& p : path) {
        const Vec2 v{p.x, p.y};
        if (!points.empty() && distance(points.back(), v) < 1e-9) continue;
        points.push_back(v);
    }
    while (points.size() > 1 && distance(points.front(), points.back()) < 1e-9) points.pop_back();
    return points;
}

// A box in wall face coordinates (u along the wall, v up), anticlockwise.
std::vector<Vec2> faceBox(double u0, double v0, double u1, double v1)
{
    return {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
}

// Where a line along a straight wall, w across it from the centre line, runs inside a polygon: pairs of u
// values from where it goes in to where it comes out, by the even odd rule.
std::vector<std::pair<double, double>> lineInside(const std::vector<Vec2>& polygon, Vec2 origin, Vec2 along, Vec2 across,
                                                  double w)
{
    std::vector<double> crossings;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Vec2 p = polygon[i];
        const Vec2 q = polygon[(i + 1) % polygon.size()];
        const Vec2 dp{p.x - origin.x, p.y - origin.y};
        const Vec2 dq{q.x - origin.x, q.y - origin.y};
        const double sp = dot(dp, across) - w;
        const double sq = dot(dq, across) - w;
        if ((sp > 0.0) == (sq > 0.0)) continue;
        const double up = dot(dp, along);
        const double uq = dot(dq, along);
        crossings.push_back(up + (uq - up) * sp / (sp - sq));
    }
    std::sort(crossings.begin(), crossings.end());
    std::vector<std::pair<double, double>> out;
    for (std::size_t i = 0; i + 1 < crossings.size(); i += 2) out.emplace_back(crossings[i], crossings[i + 1]);
    return out;
}

// An outer ring and the holes inside it.
struct FaceArea {
    std::vector<Vec2> outline;
    std::vector<std::vector<Vec2>> holes;
};

// Sorts the rings of a Clipper result into outer rings, each with the holes inside it.
std::vector<FaceArea> faceAreas(const Clipper2Lib::PathsD& paths)
{
    std::vector<FaceArea> outers;
    std::vector<std::vector<Vec2>> holes;
    for (const Clipper2Lib::PathD& path : paths) {
        std::vector<Vec2> ring = fromPath(path);
        if (ring.size() < 3) continue;
        const double area = signedArea(ring);
        if (std::fabs(area) < 1e-9) continue;
        if (area > 0.0) outers.push_back({std::move(ring), {}});
        else holes.push_back(std::move(ring));
    }
    for (std::vector<Vec2>& hole : holes) {
        std::size_t owner = outers.size();
        double ownerArea = 0.0;
        for (std::size_t i = 0; i < outers.size(); ++i) {
            if (!insidePolygon(hole.front(), outers[i].outline)) continue;
            const double area = signedArea(outers[i].outline);
            if (owner == outers.size() || area < ownerArea) {
                owner = i;
                ownerArea = area;
            }
        }
        if (owner < outers.size()) outers[owner].holes.push_back(std::move(hole));
    }
    return outers;
}

}

// Adds a fill unless its id is taken or badly formed.
bool registerOpeningFill(std::unique_ptr<OpeningFill> fill)
{
    if (!fill) return false;
    const std::string id(fill->id());
    if (!isLowerName(id)) return false;
    FillRegistry& r = fillRegistry();
    std::lock_guard lock(r.mutex);
    for (const auto& existing : r.fills) {
        if (existing->id() == id) return false;
    }
    r.fills.push_back(std::move(fill));
    return true;
}

// Adds the fill to the registry when the program starts.
OpeningFillRegistrar::OpeningFillRegistrar(std::unique_ptr<OpeningFill> fill)
{
    registerOpeningFill(std::move(fill));
}

// Finds a fill by its id.
const OpeningFill* findOpeningFill(std::string_view id)
{
    FillRegistry& r = fillRegistry();
    std::lock_guard lock(r.mutex);
    for (const auto& fill : r.fills) {
        if (fill->id() == id) return fill.get();
    }
    return nullptr;
}

// Lists every fill by id.
std::vector<const OpeningFill*> allOpeningFills()
{
    FillRegistry& r = fillRegistry();
    std::lock_guard lock(r.mutex);
    std::vector<const OpeningFill*> out;
    for (const auto& fill : r.fills) out.push_back(fill.get());
    std::sort(out.begin(), out.end(), [](const OpeningFill* a, const OpeningFill* b) { return a->id() < b->id(); });
    return out;
}

// The fill an opening is built with, when it names one that is registered and fits.
std::optional<std::string> openingFill(const Opening& opening)
{
    if (!opening.fill) return std::nullopt;
    const OpeningFill* fill = findOpeningFill(*opening.fill);
    if (!fill || !fill->fits(opening.type)) return std::nullopt;
    return opening.fill;
}

// Checks a fill a command would set on an opening of a type.
Status checkOpeningFill(const std::optional<std::string>& fill, OpeningType type)
{
    if (!fill) return {};
    const OpeningFill* entry = findOpeningFill(*fill);
    if (!entry) return fail(ErrorCode::NotFound, "There is no opening fill \"" + *fill + "\".");
    if (!entry->fits(type)) {
        return fail(ErrorCode::InvalidValue,
                    "The fill " + *fill + " does not fit a " + std::string(openingTypeName(type)) + " opening.");
    }
    return {};
}

// Checks the values a cladding command would set on a wall.
Status checkCladding(const CladdingZone& zone, const Floor& floor, const Wall& wall)
{
    if (!std::isfinite(zone.start) || !std::isfinite(zone.end) || !std::isfinite(zone.bottom) || !std::isfinite(zone.top) ||
        !std::isfinite(zone.depth)) {
        return fail(ErrorCode::InvalidValue, "The values of a cladding zone must be finite numbers.");
    }
    if (zone.start < 0.0) return fail(ErrorCode::InvalidValue, "The cladding start must be zero or more.");
    if (!(zone.end > zone.start)) return fail(ErrorCode::InvalidValue, "The cladding must end after it starts.");
    if (zone.bottom < 0.0) return fail(ErrorCode::InvalidValue, "The cladding bottom must be zero or more.");
    if (!(zone.top > zone.bottom)) return fail(ErrorCode::InvalidValue, "The cladding top must be above its bottom.");
    if (zone.depth < 0.005 || zone.depth > 0.2) {
        return fail(ErrorCode::InvalidValue, "The cladding depth must be from 0.005 to 0.2 metres.");
    }
    if (!detail::isMaterialName(zone.material)) {
        return fail(ErrorCode::InvalidValue, "The cladding material \"" + zone.material + "\" is not a valid name.");
    }
    const double length = wallLength(floor, wall);
    if (!(zone.start < length - kOpeningTouchTolerance)) {
        return fail(ErrorCode::InvalidValue,
                    "The cladding starts past the end of wall " + wall.id + ", which is " + metres(length) + " long.");
    }
    const double height = wallHeight(floor, wall);
    if (!(zone.bottom < height - kOpeningTouchTolerance)) {
        return fail(ErrorCode::InvalidValue,
                    "The cladding starts above the top of wall " + wall.id + ", which is " + metres(height) + " high.");
    }
    for (const CladdingZone& other : wall.cladding) {
        if (other.id == zone.id || other.side != zone.side) continue;
        const double overlapU = std::min(zone.end, other.end) - std::max(zone.start, other.start);
        const double overlapV = std::min(zone.top, other.top) - std::max(zone.bottom, other.bottom);
        if (overlapU > kOpeningTouchTolerance && overlapV > kOpeningTouchTolerance) {
            return fail(ErrorCode::InvalidValue, "The cladding overlaps " + other.id + " on wall " + wall.id + ".");
        }
    }
    return {};
}

// Works out the faces of one cladding zone.
CladdingFaces claddingFaces(const Floor& floor, const Wall& wall, const CladdingZone& zone, double elevation)
{
    CladdingFaces out;
    const WallCurve curve = wallCurve(floor, wall);
    if (!curve.valid || !(curve.length > 0.0)) return out;
    const double length = curve.length;
    const double height = wallHeight(floor, wall);
    const double side = zone.side == WallSide::Right ? 1.0 : -1.0;
    const double back = wall.thickness / 2.0;
    const double front = back + zone.depth;
    out.cut = zone.end > length + 1e-6 || zone.top > height + 1e-6 || zone.start >= length - 1e-6;

    const Vec2 origin = pointAlong(curve, 0.0);
    const Vec2 along = tangentAlong(curve, 0.0);
    const Vec2 across = scaled(rightOf(along), side);
    // A place on the plan u along the wall and w out from its centre line on the zone's side.
    const auto facePoint = [&](double u, double w) {
        if (!curve.curved) return add(add(origin, scaled(along, u)), scaled(across, w));
        const double at = std::clamp(u, 0.0, length);
        return add(pointAlong(curve, at), scaled(rightOf(tangentAlong(curve, at)), side * w));
    };

    // The face as built: on a straight wall from where the wall's outline reaches it.
    double faceStart = 0.0;
    double faceEnd = length;
    std::vector<std::vector<Vec2>> blockers; // other walls standing on the face, as (u, v) boxes
    if (!curve.curved) {
        double low = std::numeric_limits<double>::infinity();
        double high = -low;
        for (const std::vector<Vec2>& outline : wallOutline(floor, wall)) {
            for (const Vec2& p : outline) {
                const Vec2 d{p.x - origin.x, p.y - origin.y};
                if (std::fabs(dot(d, across) - back) > 1e-6) continue;
                low = std::min(low, dot(d, along));
                high = std::max(high, dot(d, along));
            }
        }
        if (low < high) {
            faceStart = low;
            faceEnd = high;
        }
        const double middle = (back + front) / 2.0;
        for (const Wall& other : floor.walls) {
            if (other.id == wall.id) continue;
            const double otherHeight = wallHeight(floor, other);
            for (const std::vector<Vec2>& outline : wallOutline(floor, other)) {
                for (const auto& [u0, u1] : lineInside(outline, origin, along, across, middle)) {
                    blockers.push_back(faceBox(u0, -kBuildCutMargin, u1, otherHeight));
                }
            }
        }
    }

    const double first = zone.start <= 1e-6 ? faceStart : std::max(zone.start, faceStart);
    const double last = zone.end >= length - 1e-6 ? faceEnd : std::min(zone.end, faceEnd);
    const double bottom = zone.bottom;
    const double top = std::min(zone.top, height);
    if (last - first <= 1e-6 || top - bottom <= 1e-6) {
        out.cut = true;
        return out;
    }

    Clipper2Lib::PathsD clips;
    for (const std::vector<Vec2>& box : blockers) clips.push_back(toPath(box));
    for (const Opening& o : floor.openings) {
        if (o.wall != wall.id || !checkOpeningFit(floor, o).ok()) continue;
        const OpeningShape* shape = findOpeningShape(o.shape);
        if (!shape) continue;
        const std::optional<OpeningCorner> start = openingCorner(floor, o, HingeEnd::Start);
        const std::optional<OpeningCorner> end = openingCorner(floor, o, HingeEnd::End);
        std::vector<Vec2> hole;
        for (const Vec2& uv : shape->outline(o.width, o.height)) {
            double u = o.offset + uv.x;
            double v = o.sill + uv.y;
            if (start && uv.x <= -o.width / 2.0 + 1e-9) u = -start->reach;
            if (end && uv.x >= o.width / 2.0 - 1e-9) u = length + end->reach;
            if (o.sill <= 1e-9 && uv.y <= 1e-9) v = -kBuildCutMargin;
            if (o.sill + o.height >= height - 1e-9 && uv.y >= o.height - 1e-9) v = height + kBuildCutMargin;
            hole.push_back({u, v});
        }
        if (hole.size() >= 3) clips.push_back(toPath(hole));
    }

    std::vector<double> breaks{first};
    if (curve.curved) {
        const int count = arcSegmentCount(curve.radius, std::fabs(curve.sweep));
        for (int k = 1; k < count; ++k) {
            const double at = length * k / count;
            if (at > first + 1e-6 && at < last - 1e-6) breaks.push_back(at);
        }
    }
    breaks.push_back(last);

    for (std::size_t k = 0; k + 1 < breaks.size(); ++k) {
        const double ua = breaks[k];
        const double ub = breaks[k + 1];
        const bool innerStart = k > 0;
        const bool innerEnd = k + 2 < breaks.size();
        const auto toWorld = [&](Vec2 uv, double w) {
            // A leaning or battered wall's face moves with the height.
            if (wallIsSloped(wall)) w += (thicknessAt(floor, wall, uv.y) - wall.thickness) / 2.0 + side * leanShiftAt(wall, uv.y);
            const Vec2 a = facePoint(ua, w);
            const Vec2 b = facePoint(ub, w);
            const double t = (uv.x - ua) / (ub - ua);
            const Vec2 plan = add(a, scaled({b.x - a.x, b.y - a.y}, t));
            const Vec2 world = planToWorld(plan);
            return Vec3{world.x, world.y, elevation + uv.y};
        };
        const Vec3 alongWorld = sub3(toWorld({ub, 0.0}, back), toWorld({ua, 0.0}, back));
        const Vec3 outWorld = sub3(toWorld({(ua + ub) / 2.0, 0.0}, front), toWorld({(ua + ub) / 2.0, 0.0}, back));

        const Clipper2Lib::PathsD strip{toPath(faceBox(ua, bottom, ub, top))};
        const Clipper2Lib::PathsD left =
            clips.empty() ? strip : Clipper2Lib::Difference(strip, clips, Clipper2Lib::FillRule::NonZero, 8);
        for (const FaceArea& area : faceAreas(left)) {
            PartFace face;
            for (const Vec2& p : area.outline) face.outline.push_back(toWorld(p, front));
            faceWay(face.outline, outWorld);
            for (const std::vector<Vec2>& hole : area.holes) {
                std::vector<Vec3> ring;
                for (const Vec2& p : hole) ring.push_back(toWorld(p, front));
                faceWay(ring, {-outWorld.x, -outWorld.y, -outWorld.z});
                face.holes.push_back(std::move(ring));
            }
            out.faces.push_back(std::move(face));

            std::vector<const std::vector<Vec2>*> rings{&area.outline};
            for (const std::vector<Vec2>& hole : area.holes) rings.push_back(&hole);
            for (const std::vector<Vec2>* ring : rings) {
                for (std::size_t i = 0; i < ring->size(); ++i) {
                    const Vec2 p = (*ring)[i];
                    const Vec2 q = (*ring)[(i + 1) % ring->size()];
                    if (distance(p, q) < 1e-9) continue;
                    const bool onStart = std::fabs(p.x - ua) < 1e-7 && std::fabs(q.x - ua) < 1e-7;
                    const bool onEnd = std::fabs(p.x - ub) < 1e-7 && std::fabs(q.x - ub) < 1e-7;
                    if ((innerStart && onStart) || (innerEnd && onEnd)) continue;
                    // Outer rings run anticlockwise and holes the other way, so the material is on the left.
                    const double du = q.x - p.x;
                    const double dv = q.y - p.y;
                    const double alongLength = std::sqrt(dot3(alongWorld, alongWorld));
                    const Vec3 unitAlong{alongWorld.x / alongLength, alongWorld.y / alongLength, alongWorld.z / alongLength};
                    const Vec3 wanted{unitAlong.x * dv, unitAlong.y * dv, -du};
                    PartFace rim;
                    rim.outline = {toWorld(p, back), toWorld(q, back), toWorld(q, front), toWorld(p, front)};
                    faceWay(rim.outline, wanted);
                    out.faces.push_back(std::move(rim));
                }
            }
        }
    }
    return out;
}

// Makes a zone over the widest free stretch of a wall face, the full height of the wall.
std::optional<CladdingZone> freeCladdingZone(const Floor& floor, const Wall& wall, WallSide side, const std::string& material)
{
    const WallCurve curve = wallCurve(floor, wall);
    if (!curve.valid) return std::nullopt;
    const double length = curve.length;
    std::vector<std::pair<double, double>> taken;
    for (const CladdingZone& zone : wall.cladding) {
        if (zone.side == side) taken.emplace_back(std::max(0.0, zone.start), std::min(length, zone.end));
    }
    std::sort(taken.begin(), taken.end());
    double bestStart = 0.0;
    double bestEnd = 0.0;
    double from = 0.0;
    for (const auto& [start, end] : taken) {
        if (start - from > bestEnd - bestStart) {
            bestStart = from;
            bestEnd = start;
        }
        from = std::max(from, end);
    }
    if (length - from > bestEnd - bestStart) {
        bestStart = from;
        bestEnd = length;
    }
    if (bestEnd - bestStart < kMinFreeCladding) return std::nullopt;
    CladdingZone zone;
    zone.side = side;
    zone.start = bestStart;
    zone.end = bestEnd;
    zone.bottom = 0.0;
    zone.top = wallHeight(floor, wall);
    zone.material = material;
    return zone;
}

// Picks the outside face's material, otherwise the catalog's first material.
std::optional<std::string> startingCladdingMaterial(const Project& project, const Wall& wall, const MaterialCatalog* materials)
{
    MaterialTarget target;
    target.kind = MaterialTarget::Kind::Wall;
    target.object = wall.id;
    target.wallFace = WallFace::Outside;
    if (const ResolvedMaterial resolved = materialAt(project, target); resolved.material.has_value()) return resolved.material;
    if (materials) {
        MaterialQuery query;
        query.limit = 1;
        const std::vector<MaterialRecord> first = materials->search(query);
        if (!first.empty()) return first.front().id;
    }
    return std::nullopt;
}

// The two walls a corner window can turn at a point, sorted by id.
std::optional<std::pair<Id, Id>> cornerWindowWalls(const Floor& floor, const Id& point)
{
    for (const Wall& w : floor.walls) {
        if (w.from != point && w.to != point) continue;
        const std::optional<CornerWalls> corner = cornerWalls(floor, w, w.from == point);
        if (!corner) return std::nullopt;
        if (w.id < corner->other->id) return std::make_pair(w.id, corner->other->id);
        return std::make_pair(corner->other->id, w.id);
    }
    return std::nullopt;
}

// The stretch of its wall an opening clears.
OpeningClear openingClearSpan(const Floor& floor, const Opening& opening)
{
    OpeningClear span{opening.offset - opening.width / 2.0, opening.offset + opening.width / 2.0};
    const Wall* wall = findWall(floor, opening.wall);
    if (!wall) return span;
    if (const std::optional<OpeningCorner> start = openingCorner(floor, opening, HingeEnd::Start)) span.from = -start->reach;
    if (const std::optional<OpeningCorner> end = openingCorner(floor, opening, HingeEnd::End)) {
        span.to = wallLength(floor, *wall) + end->reach;
    }
    return span;
}

// Finds corner glass at one jamb of an opening.
std::optional<OpeningCorner> openingCorner(const Floor& floor, const Opening& opening, HingeEnd end)
{
    const std::optional<CornerPair> pair = cornerPair(floor, opening, end);
    if (!pair || !pair->matching) return std::nullopt;
    OpeningCorner out{pair->partner->id, pair->point, pair->u, pair->reach, std::nullopt};
    if (const Opening* owner = cornerPostOwner(floor, opening, end)) out.post = owner->cornerPost;
    return out;
}

// Finds the opening of a corner pair whose post the pair uses.
const Opening* cornerPostOwner(const Floor& floor, const Opening& opening, HingeEnd end)
{
    const std::optional<CornerPair> pair = cornerPair(floor, opening, end);
    if (!pair || !pair->matching) return nullptr;
    const Opening& other = *pair->partner;
    if (!opening.corner && !other.corner) return nullptr;
    const Opening& low = opening.id < other.id ? opening : other;
    const Opening& high = opening.id < other.id ? other : opening;
    if (low.cornerPost) return &low;
    if (high.cornerPost) return &high;
    return nullptr;
}

// Lists the fills that are not built as asked and the corner glass that does not match.
std::vector<BuildProblem> facadeProblems(const Floor& floor)
{
    std::vector<BuildProblem> out;
    for (const Opening& o : floor.openings) {
        if (o.fill && !openingFill(o)) {
            const OpeningFill* entry = findOpeningFill(*o.fill);
            std::string message = entry ? "The fill " + *o.fill + " does not fit a " + std::string(openingTypeName(o.type)) +
                                              " opening, so opening " + o.id + " gets " + ownFillName(o.type) + "."
                                        : "Opening " + o.id + " asks for the fill " + *o.fill +
                                              ", which this version of Plynth does not have, so it gets " +
                                              ownFillName(o.type) + ".";
            out.push_back(facadeProblem("fill_unknown", std::move(message), floor.id, o.id));
        }
        bool paired = false;
        for (const HingeEnd end : {HingeEnd::Start, HingeEnd::End}) {
            const std::optional<CornerPair> pair = cornerPair(floor, o, end);
            paired = paired || pair.has_value();
            if (!pair || pair->matching || !(o.id < pair->partner->id)) continue;
            out.push_back(facadeProblem("corner_glass_mismatch",
                                        "Openings " + o.id + " and " + pair->partner->id + " meet at corner " + pair->point +
                                            ", but their sills or heights differ, so the corner post stays.",
                                        floor.id, o.id));
        }
        if (!o.corner || o.type != OpeningType::Window) continue;
        if (o.frame && !o.frame->empty()) {
            out.push_back(facadeProblem("corner_window_asset",
                                        "Opening " + o.id + " is a corner window with the catalog window " + *o.frame +
                                            ", so it is built as a plain window with it and the corner is not joined.",
                                        floor.id, o.id));
        } else if (!paired && o.shape == kRectangleShapeId && checkOpeningFit(floor, o).ok()) {
            out.push_back(facadeProblem("corner_window_alone",
                                        "Opening " + o.id + " is a corner window, but no window meets it at a corner of its wall, so it is built as a plain window.",
                                        floor.id, o.id));
        }
    }
    return out;
}

}

#include "plynth/core/Pergolas.h"

#include "plynth/core/WallGeometry.h"

#include "commands/CommandSupport.h"
#include "parts/PartGeometry.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>

namespace plynth {

namespace {

namespace pg = partgeometry;

constexpr double kPi = std::numbers::pi;

// Says whether a number is finite and from low to high, allowing for rounding.
bool inRange(double v, double low, double high)
{
    return std::isfinite(v) && v >= low - 1e-9 && v <= high + 1e-9;
}

// Checks a material name when one is set.
Status checkMaterial(const std::optional<std::string>& material, const std::string& path)
{
    if (material && !detail::isMaterialName(*material)) {
        return fail(ErrorCode::InvalidValue, "The material \"" + *material + "\" is not a valid name.", path);
    }
    return {};
}

// The outline without a repeated closing point.
std::vector<Vec2> outlineOf(const Pergola& pergola)
{
    return pg::withoutRepeatedPoints(pg::pointsOf(pergola.outline));
}

// Whether an outline can be built: three points, some area, no crossing.
bool buildable(const std::vector<Vec2>& outline)
{
    if (outline.size() < 3) return false;
    if (!(std::fabs(ringAreaOf(outline)) > 0.01)) return false;
    return !pg::crossesItself(outline);
}

// The distance from a point to a segment.
double distanceToSegment(Vec2 p, Vec2 a, Vec2 b)
{
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double len2 = dx * dx + dy * dy;
    double t = len2 > 1e-18 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2 : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    return std::hypot(p.x - (a.x + dx * t), p.y - (a.y + dy * t));
}

// The distance from a point to a ring; 0 when the point is inside it.
double distanceToRing(Vec2 p, const std::vector<Vec2>& ring)
{
    if (ring.size() < 3) return 1e300;
    if (insidePolygon(p, ring)) return 0.0;
    double best = 1e300;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        best = std::min(best, distanceToSegment(p, ring[i], ring[(i + 1) % ring.size()]));
    }
    return best;
}

// Whether a point lies within kPergolaWallReach of the band of a solid wall of the floor.
bool nearSolidWall(const Floor& floor, Vec2 p)
{
    for (const Wall& wall : floor.walls) {
        if (!isSolidWall(wall)) continue;
        for (const std::vector<Vec2>& band : wallOutline(floor, wall)) {
            if (distanceToRing(p, band) <= kPergolaWallReach + 1e-9) return true;
        }
    }
    return false;
}

// Whether the edge from a to b is a ledger: its ends and middle all lie near a solid wall.
bool edgeOnWall(const Floor& floor, Vec2 a, Vec2 b)
{
    const Vec2 mid{(a.x + b.x) / 2.0, (a.y + b.y) / 2.0};
    return nearSolidWall(floor, a) && nearSolidWall(floor, b) && nearSolidWall(floor, mid);
}

// The places of the posts on the plan, in the order of the outline.
std::vector<Vec2> postPoints(const Floor& floor, const Pergola& pergola)
{
    std::vector<Vec2> out;
    const std::vector<Vec2> outline = outlineOf(pergola);
    const std::size_t n = outline.size();
    if (n < 3) return out;
    std::vector<bool> ledger;
    ledger.reserve(n);
    for (std::size_t i = 0; i < n; ++i) ledger.push_back(edgeOnWall(floor, outline[i], outline[(i + 1) % n]));
    const double spacing = std::max(pergola.postSpacing, kMinPergolaPostSpacing);
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t previous = (i + n - 1) % n;
        if (!ledger[previous] || !ledger[i]) out.push_back(outline[i]);
        if (ledger[i]) continue;
        const Vec2 a = outline[i];
        const Vec2 b = outline[(i + 1) % n];
        const double length = std::hypot(b.x - a.x, b.y - a.y);
        const int pieces = std::max(1, static_cast<int>(std::ceil(length / spacing - 1e-9)));
        for (int k = 1; k < pieces; ++k) {
            const double t = static_cast<double>(k) / pieces;
            out.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t});
        }
    }
    return out;
}

// How many lines of this spacing fit across an outline in a direction: the width across the lines divided by the
// spacing, rounded up, at least one.
int lineCount(const std::vector<Vec2>& outline, double degrees, double spacing)
{
    const double a = degrees * kPi / 180.0;
    const Vec2 across{-std::sin(a), std::cos(a)};
    double low = 1e300;
    double high = -1e300;
    for (const Vec2& p : outline) {
        const double s = p.x * across.x + p.y * across.y;
        low = std::min(low, s);
        high = std::max(high, s);
    }
    if (!(high > low) || !(spacing > 0.0)) return 0;
    const double count = std::ceil((high - low) / spacing - 1e-9);
    return count > 1e6 ? 1000000 : std::max(1, static_cast<int>(count));
}

// The lines running along a direction, evenly spread across the outline and cut to it.
std::vector<PergolaLine> linesAlong(const std::vector<Vec2>& outline, double degrees, double spacing)
{
    std::vector<PergolaLine> out;
    if (!buildable(outline)) return out;
    const int count = lineCount(outline, degrees, spacing);
    if (count <= 0 || count > kMaxPergolaLines) return out;
    const double a = degrees * kPi / 180.0;
    const Vec2 along{std::cos(a), std::sin(a)};
    const Vec2 across{-std::sin(a), std::cos(a)};
    double low = 1e300;
    double high = -1e300;
    for (const Vec2& p : outline) {
        const double s = p.x * across.x + p.y * across.y;
        low = std::min(low, s);
        high = std::max(high, s);
    }
    const std::size_t n = outline.size();
    for (int k = 0; k < count; ++k) {
        const double s = low + (k + 0.5) * (high - low) / count;
        std::vector<double> hits;
        for (std::size_t i = 0; i < n; ++i) {
            const Vec2 p = outline[i];
            const Vec2 q = outline[(i + 1) % n];
            const double sp = p.x * across.x + p.y * across.y;
            const double sq = q.x * across.x + q.y * across.y;
            if ((sp <= s) == (sq <= s)) continue;
            const double t = (s - sp) / (sq - sp);
            const Vec2 at{p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t};
            hits.push_back(at.x * along.x + at.y * along.y);
        }
        std::sort(hits.begin(), hits.end());
        for (std::size_t i = 0; i + 1 < hits.size(); i += 2) {
            if (hits[i + 1] - hits[i] < 1e-3) continue;
            out.push_back({{across.x * s + along.x * hits[i], across.y * s + along.y * hits[i]},
                           {across.x * s + along.x * hits[i + 1], across.y * s + along.y * hits[i + 1]}});
        }
    }
    return out;
}

// The gap between battens: none under glass, a default gap for slats with no gap set, else the pergola's own.
double battenGap(const Pergola& pergola)
{
    if (pergola.covering && *pergola.covering == kCoveringGlass) return 0.0;
    if (pergola.covering && *pergola.covering == kCoveringSlats && !(pergola.slatSpacing > 0.0)) return kDefaultSlatGap;
    return pergola.slatSpacing;
}

// Whether the posts and lines of an outline are within the limits.
bool withinLimits(const Floor& floor, const Pergola& pergola, const std::vector<Vec2>& outline)
{
    if (static_cast<int>(postPoints(floor, pergola).size()) > kMaxPergolaPosts) return false;
    const double direction = pergolaDirection(pergola);
    if (lineCount(outline, direction, pergola.rafterSpacing) > kMaxPergolaLines) return false;
    if (battenGap(pergola) > 0.0 && lineCount(outline, direction + 90.0, battenGap(pergola) + pergola.rafterWidth) > kMaxPergolaLines) return false;
    return true;
}

}

// Checks the values of a pergola.
Status checkPergolaValues(const Pergola& pergola, const std::string& path)
{
    for (const PlanXY& p : pergola.outline) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
            return fail(ErrorCode::InvalidValue, "The pergola outline must be finite numbers.", path + "/outline");
        }
    }
    if (!inRange(pergola.height, kMinPergolaHeight, kMaxPergolaHeight)) {
        return fail(ErrorCode::InvalidValue, "The pergola height must be from 1 to 8 metres.", path + "/height");
    }
    if (pergola.direction && !std::isfinite(*pergola.direction)) {
        return fail(ErrorCode::InvalidValue, "The pergola direction must be a number.", path + "/direction");
    }
    if (!findColumnShape(pergola.postShape)) {
        std::string known;
        for (const ColumnShape* s : allColumnShapes()) {
            if (!known.empty()) known += ", ";
            known += std::string(s->id());
        }
        return fail(ErrorCode::InvalidValue,
                    "The post shape \"" + pergola.postShape + "\" is not known. Known shapes: " + known + ".",
                    path + "/post_shape");
    }
    if (!inRange(pergola.postWidth, kMinColumnWidth, kMaxColumnWidth)) {
        return fail(ErrorCode::InvalidValue, "The post width must be from 0.05 to 2 metres.", path + "/post_width");
    }
    if (!inRange(pergola.postSpacing, kMinPergolaPostSpacing, kMaxPergolaPostSpacing)) {
        return fail(ErrorCode::InvalidValue, "The post spacing must be from 0.5 to 12 metres.", path + "/post_spacing");
    }
    if (!inRange(pergola.beamDepth, kMinBeamSize, kMaxBeamSize)) {
        return fail(ErrorCode::InvalidValue, "The beam depth must be from 0.03 to 1 metre.", path + "/beam_depth");
    }
    if (!inRange(pergola.beamWidth, kMinBeamSize, kMaxBeamSize)) {
        return fail(ErrorCode::InvalidValue, "The beam width must be from 0.03 to 1 metre.", path + "/beam_width");
    }
    if (!inRange(pergola.rafterDepth, kMinRafterSize, kMaxRafterSize)) {
        return fail(ErrorCode::InvalidValue, "The rafter depth must be from 0.02 to 0.5 metres.", path + "/rafter_depth");
    }
    if (!inRange(pergola.rafterWidth, kMinRafterSize, kMaxRafterSize)) {
        return fail(ErrorCode::InvalidValue, "The rafter width must be from 0.02 to 0.5 metres.", path + "/rafter_width");
    }
    if (!inRange(pergola.rafterSpacing, kMinRafterSpacing, kMaxRafterSpacing)) {
        return fail(ErrorCode::InvalidValue, "The rafter spacing must be from 0.1 to 3 metres.", path + "/rafter_spacing");
    }
    if (pergola.rafterSpacing < pergola.rafterWidth + 0.005) {
        return fail(ErrorCode::InvalidValue, "The rafter spacing must be wider than a rafter.", path + "/rafter_spacing");
    }
    if (!std::isfinite(pergola.slatSpacing) || pergola.slatSpacing < 0.0 || pergola.slatSpacing > kMaxRafterSpacing) {
        return fail(ErrorCode::InvalidValue, "The slat spacing must be 0 for none, or up to 3 metres.", path + "/slat_spacing");
    }
    if (pergola.slatSpacing > 0.0 && pergola.slatSpacing < kMinSlatGap) {
        return fail(ErrorCode::InvalidValue, "The slat spacing must be 0 for none, or at least 0.02 metres.", path + "/slat_spacing");
    }
    if (pergola.covering && *pergola.covering != kCoveringSlats && *pergola.covering != kCoveringGlass) {
        return fail(ErrorCode::InvalidValue, "The pergola covering must be slats or glass, or left out for none.", path + "/covering");
    }
    if (const Status s = checkMaterial(pergola.material, path + "/material"); !s.ok()) return s;
    return checkMaterial(pergola.postMaterial, path + "/post_material");
}

// Checks a pergola against the floor it stands on.
Status checkPergola(const Pergola& pergola, const Floor& floor)
{
    if (const Status s = checkPergolaValues(pergola, std::string()); !s.ok()) return s;
    const std::vector<Vec2> outline = outlineOf(pergola);
    if (outline.size() < 3) return fail(ErrorCode::InvalidValue, "An outline needs at least three points.");
    if (!(std::fabs(ringAreaOf(outline)) > 0.01)) {
        return fail(ErrorCode::InvalidValue, "The outline must enclose more than 0.01 square metres.");
    }
    if (pg::crossesItself(outline)) return fail(ErrorCode::InvalidValue, "The pergola outline crosses itself.");
    if (!withinLimits(floor, pergola, outline)) {
        return fail(ErrorCode::InvalidValue, "The pergola would need too many posts or rafters. Use wider spacing.");
    }
    return {};
}

// The rafter direction in degrees.
double pergolaDirection(const Pergola& pergola)
{
    double degrees = 0.0;
    if (pergola.direction) {
        degrees = *pergola.direction;
    } else {
        const std::vector<Vec2> outline = outlineOf(pergola);
        double longest = -1.0;
        for (std::size_t i = 0; i < outline.size(); ++i) {
            const Vec2 a = outline[i];
            const Vec2 b = outline[(i + 1) % outline.size()];
            const double length = std::hypot(b.x - a.x, b.y - a.y);
            if (length > longest + 1e-9) {
                longest = length;
                degrees = std::atan2(b.y - a.y, b.x - a.x) * 180.0 / kPi + 90.0;
            }
        }
    }
    degrees = std::fmod(degrees, 180.0);
    if (degrees < 0.0) degrees += 180.0;
    return degrees;
}

// Which edges are ledgers.
std::vector<bool> pergolaWallEdges(const Floor& floor, const Pergola& pergola)
{
    std::vector<bool> out;
    const std::vector<Vec2> outline = outlineOf(pergola);
    for (std::size_t i = 0; i < outline.size(); ++i) {
        out.push_back(outline.size() >= 3 && edgeOnWall(floor, outline[i], outline[(i + 1) % outline.size()]));
    }
    return out;
}

// The posts as columns.
std::vector<Column> pergolaPosts(const Plan&, const Floor& floor, const Pergola& pergola)
{
    std::vector<Column> out;
    int number = 1;
    for (const Vec2& p : postPoints(floor, pergola)) {
        Column column;
        column.id = pergola.id + "_p" + std::to_string(number++);
        column.x = p.x;
        column.y = p.y;
        column.shape = pergola.postShape;
        column.width = pergola.postWidth;
        column.material = pergola.postMaterial;
        out.push_back(std::move(column));
    }
    return out;
}

// The rafter lines.
std::vector<PergolaLine> pergolaRafters(const Pergola& pergola)
{
    return linesAlong(outlineOf(pergola), pergolaDirection(pergola), pergola.rafterSpacing);
}

// The batten lines.
std::vector<PergolaLine> pergolaBattens(const Pergola& pergola)
{
    const double gap = battenGap(pergola);
    if (!(gap > 0.0)) return {};
    return linesAlong(outlineOf(pergola), pergolaDirection(pergola) + 90.0, gap + pergola.rafterWidth);
}

// The problems of the pergolas of one floor.
std::vector<BuildProblem> pergolaProblems(const Floor& floor)
{
    std::vector<BuildProblem> out;
    const auto add = [&](const char* code, BuildSeverity severity, std::string message, const Id& object) {
        BuildProblem p;
        p.code = code;
        p.severity = severity;
        p.message = std::move(message);
        p.floor = floor.id;
        p.object = object;
        p.step = std::string(kCheckStep);
        out.push_back(std::move(p));
    };
    for (const Pergola& pergola : floor.pergolas) {
        const std::vector<Vec2> outline = outlineOf(pergola);
        if (!buildable(outline)) {
            add("pergola_outline_invalid", BuildSeverity::Error,
                "The outline of pergola " + pergola.id + " crosses itself or has no area, so it is left out.", pergola.id);
            continue;
        }
        if (!withinLimits(floor, pergola, outline)) {
            add("pergola_too_many_parts", BuildSeverity::Error,
                "Pergola " + pergola.id + " would need too many posts or rafters, so it is left out. Use wider spacing.",
                pergola.id);
            continue;
        }
        if (!findColumnShape(pergola.postShape)) {
            add("pergola_post_shape_unknown", BuildSeverity::Warning,
                "Pergola " + pergola.id + " has the unknown post shape " + pergola.postShape + ", so it has no posts.",
                pergola.id);
        }
    }
    return out;
}

}

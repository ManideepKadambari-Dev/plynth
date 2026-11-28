#include "plynth/core/Site.h"

#include "plynth/core/BuildGeometry.h"
#include "plynth/core/Railings.h"

#include "SiteSupport.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>

namespace plynth {

namespace {

// Says whether a number is finite and from low to high, allowing for rounding.
bool inRange(double v, double low, double high)
{
    return std::isfinite(v) && v >= low - 1e-9 && v <= high + 1e-9;
}

// Says whether text is a name as the plan format takes it: letters, digits, "_" and "-", at most 128 characters.
bool wellFormedName(const std::string& name)
{
    if (name.empty() || name.size() > 128) return false;
    for (const char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

// A number for a sentence, without trailing zeros.
std::string number(double v)
{
    char text[32];
    std::snprintf(text, sizeof text, "%.3f", v);
    std::string out(text);
    while (!out.empty() && out.back() == '0') out.pop_back();
    if (!out.empty() && out.back() == '.') out.pop_back();
    return out;
}

// Refuses a material that is set but badly named.
Status checkMaterial(const std::optional<std::string>& material, const std::string& what)
{
    if (material && !wellFormedName(*material)) {
        return fail(ErrorCode::InvalidValue, "The " + what + " material \"" + *material + "\" is not a valid name.");
    }
    return {};
}

// The area a closed outline encloses, in square metres.
double outlineArea(const std::vector<PlanXY>& outline)
{
    double twice = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const PlanXY& a = outline[i];
        const PlanXY& b = outline[(i + 1) % outline.size()];
        twice += a.x * b.y - b.x * a.y;
    }
    return std::fabs(twice) / 2.0;
}

// What a boundary is called in a sentence.
std::string boundaryWord(const SiteBoundary& boundary)
{
    return boundary.kind == BoundaryKind::Wall ? "boundary wall" : "fence";
}

// Checks the gates of a boundary against its line: each on one straight piece and none overlapping another.
Status checkGates(const SiteBoundary& boundary, const BoundaryLine& line)
{
    for (const Gate& gate : boundary.gates) {
        const std::string name = gate.id.empty() ? std::string("The gate") : "The gate " + gate.id;
        if (!gate.id.empty() && !isValidId(gate.id)) return fail(ErrorCode::InvalidValue, name + " has an id that is not valid.");
        if (!inRange(gate.width, 0.5, 6.0)) return fail(ErrorCode::InvalidValue, "The gate width must be from 0.5 to 6 metres.");
        if (!std::isfinite(gate.offset)) return fail(ErrorCode::InvalidValue, "The gate offset must be a finite number.");
        const double from = gate.offset - gate.width / 2.0;
        const double to = gate.offset + gate.width / 2.0;
        if (!linePieceHolding(line, from, to)) {
            return fail(ErrorCode::InvalidValue,
                        name + " must lie wholly on one straight piece of the " + boundaryWord(boundary) + " line.");
        }
        if (Status s = checkMaterial(gate.material, "gate"); !s.ok()) return s;
    }
    std::vector<std::pair<double, double>> sorted;
    for (const Gate& gate : boundary.gates) sorted.emplace_back(gate.offset - gate.width / 2.0, gate.offset + gate.width / 2.0);
    std::sort(sorted.begin(), sorted.end());
    for (std::size_t i = 1; i < sorted.size(); ++i) {
        if (sorted[i].first < sorted[i - 1].second - site::kOnRunSlack) {
            return fail(ErrorCode::InvalidValue, "Two gates of the " + boundaryWord(boundary) + " overlap.");
        }
    }
    return {};
}

}

// Checks the values a fence or boundary wall command would set.
Status checkSiteBoundary(const SiteBoundary& boundary)
{
    for (const PlanXY& p : boundary.points) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
            return fail(ErrorCode::InvalidValue, "The " + boundaryWord(boundary) + " line points must be finite numbers.");
        }
    }
    if (boundary.points.size() < 2) {
        return fail(ErrorCode::InvalidValue, "A " + boundaryWord(boundary) + " line needs at least two points.");
    }
    const BoundaryLine line = boundaryLine(boundary);
    if (boundary.closed && line.points.size() < 3) {
        return fail(ErrorCode::InvalidValue, "A closed " + boundaryWord(boundary) + " line needs at least three points.");
    }
    if (line.starts.empty()) {
        return fail(ErrorCode::InvalidValue, "Each piece of a " + boundaryWord(boundary) + " line must be at least " +
                                                 number(kMinRailingSegment) + " m long.");
    }
    for (const double piece : line.lengths) {
        if (piece < kMinRailingSegment - 1e-9) {
            return fail(ErrorCode::InvalidValue, "Each piece of a " + boundaryWord(boundary) + " line must be at least " +
                                                     number(kMinRailingSegment) + " m long.");
        }
    }
    if (line.length > kMaxRailingLength + 1e-9) {
        return fail(ErrorCode::InvalidValue,
                    "A " + boundaryWord(boundary) + " line must be at most " + number(kMaxRailingLength) + " m long.");
    }
    if (!inRange(boundary.height, 0.3, 4.0)) {
        return fail(ErrorCode::InvalidValue, "The " + boundaryWord(boundary) + " height must be from 0.3 to 4 metres.");
    }
    if (!inRange(boundary.thickness, 0.02, 1.0)) {
        return fail(ErrorCode::InvalidValue, "The " + boundaryWord(boundary) + " thickness must be from 0.02 to 1 metre.");
    }
    if (!wellFormedName(boundary.style)) return fail(ErrorCode::InvalidValue, "The fence style is not a valid name.");
    if (boundary.kind == BoundaryKind::Fence) {
        const RailingStyle* style = findRailingStyle(boundary.style);
        if (!style) return fail(ErrorCode::InvalidValue, "There is no railing style \"" + boundary.style + "\".");
        if (!inRange(boundary.height, style->minHeight(), style->maxHeight())) {
            return fail(ErrorCode::InvalidValue, "A fence of " + std::string(style->name()) + " must be from " +
                                                     number(style->minHeight()) + " to " + number(style->maxHeight()) +
                                                     " m tall.");
        }
    }
    if (Status s = checkMaterial(boundary.material, boundaryWord(boundary)); !s.ok()) return s;
    return checkGates(boundary, line);
}

// Checks the values a path, driveway, paving or lawn command would set.
Status checkSiteSurface(const SiteSurface& surface)
{
    for (const PlanXY& p : surface.outline) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
            return fail(ErrorCode::InvalidValue, "The surface outline points must be finite numbers.");
        }
    }
    if (surface.outline.size() < 3) return fail(ErrorCode::InvalidValue, "A surface outline needs at least three points.");
    if (!(outlineArea(surface.outline) > 0.01)) {
        return fail(ErrorCode::InvalidValue, "The surface outline must enclose more than 0.01 square metres.");
    }
    if (!inRange(surface.thickness, 0.0, 0.5)) {
        return fail(ErrorCode::InvalidValue, "The surface thickness must be from 0 to 0.5 metres.");
    }
    return checkMaterial(surface.material, "surface");
}

// Checks the values a ground command would set.
Status checkSiteGround(const SiteGround& ground)
{
    if (!inRange(ground.margin, 0.0, 500.0)) {
        return fail(ErrorCode::InvalidValue, "The ground margin must be from 0 to 500 metres.");
    }
    return checkMaterial(ground.material, "ground");
}

// Checks the values a foundation command would set.
Status checkFoundation(const Foundation& foundation)
{
    if (!inRange(foundation.height, 0.05, 2.0)) {
        return fail(ErrorCode::InvalidValue, "The foundation height must be from 0.05 to 2 metres.");
    }
    if (!inRange(foundation.stepOut, 0.0, 0.3)) {
        return fail(ErrorCode::InvalidValue, "The foundation step out must be from 0 to 0.3 metres.");
    }
    return checkMaterial(foundation.material, "foundation");
}

// Adds up the straight pieces of a boundary's line.
double boundaryLength(const SiteBoundary& boundary)
{
    return boundaryLine(boundary).length;
}

// Works out a boundary's line: repeats dropped, a last point on the first closing it, and the pieces measured.
BoundaryLine boundaryLine(const SiteBoundary& boundary)
{
    BoundaryLine line;
    for (const PlanXY& p : boundary.points) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) return {};
        const Vec2 v{p.x, p.y};
        if (line.points.empty() || distance(line.points.back(), v) >= site::kSamePoint) line.points.push_back(v);
    }
    line.closed = boundary.closed;
    if (line.points.size() >= 3 && distance(line.points.front(), line.points.back()) < site::kSamePoint) {
        line.points.pop_back();
        line.closed = true;
    }
    if (line.points.size() < 3) line.closed = false;
    const std::size_t n = line.points.size();
    if (n < 2) return line;
    const std::size_t pieces = line.closed ? n : n - 1;
    for (std::size_t i = 0; i < pieces; ++i) {
        const double piece = distance(line.points[i], line.points[(i + 1) % n]);
        line.starts.push_back(line.length);
        line.lengths.push_back(piece);
        line.length += piece;
    }
    return line;
}

// Finds the piece whose start and end hold both distances.
std::optional<std::size_t> linePieceHolding(const BoundaryLine& line, double from, double to)
{
    if (!std::isfinite(from) || !std::isfinite(to) || from > to) return std::nullopt;
    for (std::size_t i = 0; i < line.starts.size(); ++i) {
        if (from >= line.starts[i] - site::kOnRunSlack && to <= line.starts[i] + line.lengths[i] + site::kOnRunSlack) return i;
    }
    return std::nullopt;
}

// Walks the pieces until the distance is reached.
Vec2 linePointAt(const BoundaryLine& line, double s)
{
    const std::size_t n = line.points.size();
    if (n == 0) return {};
    if (line.starts.empty() || line.length <= 0.0 || !std::isfinite(s)) return line.points.front();
    if (line.closed) {
        s = std::fmod(s, line.length);
        if (s < 0.0) s += line.length;
    }
    s = std::clamp(s, 0.0, line.length);
    for (std::size_t i = 0; i < line.starts.size(); ++i) {
        if (s <= line.starts[i] + line.lengths[i] || i + 1 == line.starts.size()) {
            const Vec2 a = line.points[i];
            const Vec2 b = line.points[(i + 1) % n];
            const double t = line.lengths[i] > 0.0 ? std::clamp((s - line.starts[i]) / line.lengths[i], 0.0, 1.0) : 0.0;
            return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
        }
    }
    return line.points.back();
}

// Lists the ends of the stretch and every corner strictly between them.
std::vector<Vec2> lineStretch(const BoundaryLine& line, double from, double to)
{
    std::vector<Vec2> out;
    const std::size_t n = line.points.size();
    if (n < 2 || line.starts.empty() || !(to - from > site::kSamePoint)) return out;
    out.push_back(linePointAt(line, from));
    const std::size_t corners = line.closed ? 2 * n : n;
    for (std::size_t k = 0; k < corners; ++k) {
        const double at = line.closed ? line.starts[k % n] + static_cast<double>(k / n) * line.length
                                      : (k < line.starts.size() ? line.starts[k] : line.length);
        if (at > from + site::kSamePoint && at < to - site::kSamePoint) out.push_back(line.points[k % n]);
    }
    out.push_back(linePointAt(line, to));
    return out;
}

// Tries every piece and keeps the nearest place.
LinePlace placeOnLine(const BoundaryLine& line, Vec2 at)
{
    LinePlace best;
    best.distance = std::numeric_limits<double>::infinity();
    const std::size_t n = line.points.size();
    for (std::size_t i = 0; i < line.starts.size(); ++i) {
        const SegmentProjection p = projectOntoSegment(at, line.points[i], line.points[(i + 1) % n]);
        if (p.distance < best.distance) {
            best.distance = p.distance;
            best.offset = line.starts[i] + p.offset;
            best.piece = i;
            best.pieceStart = line.starts[i];
            best.pieceEnd = line.starts[i] + line.lengths[i];
        }
    }
    return best;
}

// Places the gates that fit, then lists the stretches between them.
BoundaryLayout boundaryLayout(const SiteBoundary& boundary)
{
    BoundaryLayout layout;
    layout.line = boundaryLine(boundary);
    const BoundaryLine& line = layout.line;
    if (line.starts.empty() || line.length <= 0.0) return layout;
    for (std::size_t i = 0; i < boundary.gates.size(); ++i) {
        const Gate& gate = boundary.gates[i];
        const double from = gate.offset - gate.width / 2.0;
        const double to = gate.offset + gate.width / 2.0;
        if (!(gate.width > 0.0) || !linePieceHolding(line, from, to)) {
            layout.offLine.push_back(i);
            continue;
        }
        const bool overlaps = std::any_of(layout.gates.begin(), layout.gates.end(), [&](const PlacedGate& other) {
            return from < other.to - site::kOnRunSlack && to > other.from + site::kOnRunSlack;
        });
        if (overlaps) {
            layout.overlapping.push_back(i);
            continue;
        }
        layout.gates.push_back({i, std::max(0.0, from), std::min(line.length, to)});
    }
    std::sort(layout.gates.begin(), layout.gates.end(), [](const PlacedGate& a, const PlacedGate& b) { return a.from < b.from; });

    const std::vector<PlacedGate>& gates = layout.gates;
    if (gates.empty()) {
        std::vector<Vec2> whole = lineStretch(line, 0.0, line.length);
        if (line.closed && !whole.empty()) whole.back() = whole.front();
        if (whole.size() >= 2) layout.stretches.push_back(std::move(whole));
        return layout;
    }
    const double room = boundary.kind == BoundaryKind::Wall ? 0.0 : kGatePostRoom;
    std::vector<std::pair<double, double>> spans;
    for (std::size_t i = 0; i + 1 < gates.size(); ++i) spans.emplace_back(gates[i].to + room, gates[i + 1].from - room);
    if (line.closed) {
        spans.emplace_back(gates.back().to + room, gates.front().from + line.length - room);
    } else {
        spans.emplace(spans.begin(), 0.0, gates.front().from - room);
        spans.emplace_back(gates.back().to + room, line.length);
    }
    for (const auto& [from, to] : spans) {
        std::vector<Vec2> stretch = lineStretch(line, from, to);
        if (stretch.size() >= 2) layout.stretches.push_back(std::move(stretch));
    }
    return layout;
}

// Runs the site maker on a copy of the plan that holds only what the element's problems depend on.
std::vector<BuildProblem> siteProblems(const Plan& plan, std::string_view id)
{
    std::vector<BuildProblem> out;
    if (plan.floors.empty() || id.empty()) return out;
    Project project;
    project.plan = plan;
    Site& site = project.plan.site;
    site.ground.enabled = false;
    std::vector<Id> wanted{Id(id)};
    const SiteBoundary* owner = nullptr;
    if (const SiteBoundary* boundary = findBoundary(plan, id)) {
        for (const Gate& gate : boundary->gates) wanted.push_back(gate.id);
        site.boundaries = {*boundary};
        site.surfaces.clear();
    } else if (findGate(plan, id, &owner) && owner) {
        site.boundaries = {*owner};
        site.surfaces.clear();
    } else if (findSiteSurface(plan, id)) {
        site.boundaries.clear();
    } else {
        return out;
    }
    const std::vector<double> levels = floorElevations(project.plan);
    const std::vector<FloorBuild> floors;
    PartInput input;
    input.project = &project;
    input.levels = &levels;
    input.floors = &floors;
    for (const PartMaker* maker : allPartMakers()) {
        if (maker->id() != "site") continue;
        for (BuildProblem& problem : maker->siteParts(input).problems) {
            if (std::find(wanted.begin(), wanted.end(), problem.object) != wanted.end()) out.push_back(std::move(problem));
        }
    }
    return out;
}

}

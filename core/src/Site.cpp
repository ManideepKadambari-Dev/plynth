#include "plynth/core/Site.h"

#include "plynth/core/Railings.h"

#include "SiteSupport.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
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
Status checkGates(const SiteBoundary& boundary, const site::BoundaryLine& line)
{
    for (const Gate& gate : boundary.gates) {
        const std::string name = gate.id.empty() ? std::string("The gate") : "The gate " + gate.id;
        if (!gate.id.empty() && !isValidId(gate.id)) return fail(ErrorCode::InvalidValue, name + " has an id that is not valid.");
        if (!inRange(gate.width, 0.5, 6.0)) return fail(ErrorCode::InvalidValue, "The gate width must be from 0.5 to 6 metres.");
        if (!std::isfinite(gate.offset)) return fail(ErrorCode::InvalidValue, "The gate offset must be a finite number.");
        const double from = gate.offset - gate.width / 2.0;
        const double to = gate.offset + gate.width / 2.0;
        if (!site::pieceHolding(line, from, to)) {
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
    const site::BoundaryLine line = site::boundaryLineOf(boundary);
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
    return site::boundaryLineOf(boundary).length;
}

}

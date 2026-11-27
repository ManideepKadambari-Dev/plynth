#include "plynth/core/Decks.h"

#include "plynth/core/Geometry.h"
#include "plynth/core/Openings.h"

#include "parts/DeckShape.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace plynth {

namespace {

// Says whether a number is finite and from low to high, allowing for rounding.
bool inRange(double v, double low, double high)
{
    return std::isfinite(v) && v >= low - 1e-9 && v <= high + 1e-9;
}

// Says whether text is a catalog name: letters, digits, "_" and "-", at most 128 characters.
bool wellFormedName(const std::string& name)
{
    if (name.empty() || name.size() > 128) return false;
    for (char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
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

// The plan points of a deck's outline.
std::vector<Vec2> outlineOf(const Deck& deck)
{
    std::vector<Vec2> out;
    for (const PlanXY& p : deck.outline) out.push_back({p.x, p.y});
    return out;
}

// How far along the line from from in direction way (in lengths of way) it first meets a polygon: 0 when from is
// inside it, empty when it never does.
std::optional<double> firstMeeting(Vec2 from, Vec2 way, const std::vector<Vec2>& polygon)
{
    if (polygon.size() < 3) return std::nullopt;
    if (insidePolygon(from, polygon)) return 0.0;
    std::optional<double> best;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Vec2 a = polygon[i];
        const Vec2 b = polygon[(i + 1) % polygon.size()];
        const Vec2 edge{b.x - a.x, b.y - a.y};
        const double cross = way.x * edge.y - way.y * edge.x;
        if (std::fabs(cross) < 1e-12) continue;
        const Vec2 gap{a.x - from.x, a.y - from.y};
        const double t = (gap.x * edge.y - gap.y * edge.x) / cross;
        const double s = (gap.x * way.y - gap.y * way.x) / cross;
        if (t < 0.0 || s < -1e-9 || s > 1.0 + 1e-9) continue;
        if (!best || t < *best) best = t;
    }
    return best;
}

}

// Checks the values a deck command would set.
Status checkDeck(const Deck& deck)
{
    for (const PlanXY& p : deck.outline) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
            return fail(ErrorCode::InvalidValue, "The deck outline points must be finite numbers.");
        }
    }
    if (deck.outline.size() < 3) return fail(ErrorCode::InvalidValue, "A deck outline needs at least three points.");
    if (!(outlineArea(deck.outline) > 0.01)) {
        return fail(ErrorCode::InvalidValue, "The deck outline must enclose more than 0.01 square metres.");
    }
    if (!inRange(deck.top, 0.0, 10.0)) return fail(ErrorCode::InvalidValue, "The deck top must be from 0 to 10 metres.");
    if (!inRange(deck.thickness, 0.05, 1.0)) {
        return fail(ErrorCode::InvalidValue, "The deck thickness must be from 0.05 to 1 metre.");
    }
    if (deck.material && !wellFormedName(*deck.material)) {
        return fail(ErrorCode::InvalidValue, "The deck material \"" + *deck.material + "\" is not a valid name.");
    }
    if (deck.skirtMaterial && !wellFormedName(*deck.skirtMaterial)) {
        return fail(ErrorCode::InvalidValue, "The skirt material \"" + *deck.skirtMaterial + "\" is not a valid name.");
    }
    return {};
}

// Finds the highest deck of the floor under a plan point and gives its top.
std::optional<double> deckTopAt(const Floor& floor, double x, double y)
{
    std::optional<double> top;
    for (const Deck& deck : floor.decks) {
        if (deck.outline.size() < 3) continue;
        std::vector<Vec2> outline;
        for (const PlanXY& p : deck.outline) outline.push_back({p.x, p.y});
        if (!insidePolygon({x, y}, outline)) continue;
        if (!top || deck.top > *top) top = deck.top;
    }
    return top;
}

// Finds the problems of the decks of a floor by the deck maker's rules.
std::vector<DeckProblem> deckProblems(const Plan& plan, const Floor& floor)
{
    (void)plan;
    std::vector<DeckProblem> out;
    for (const Deck& deck : floor.decks) {
        const std::vector<Vec2> outline = outlineOf(deck);
        if (!deckshape::simpleOutline(outline)) {
            out.push_back({deck.id, "deck_outline_invalid", true,
                           "Deck " + deck.id + " has an outline that crosses itself or has no area, so it is left out."});
            continue;
        }
        if (deckshape::cutByWalls(floor, outline).empty()) {
            out.push_back({deck.id, "deck_outline_invalid", true, "Deck " + deck.id + " lies wholly on walls, so it is left out."});
            continue;
        }
        if (deckshape::insideShare(floor, outline) > 0.5) {
            out.push_back({deck.id, "deck_inside_building", false,
                           "Deck " + deck.id + " lies mostly inside the walls of " + floor.name + "."});
        }
    }
    return out;
}

// Finds what new outside steps climb to: the deck under their end, else the first deck or door ahead of them.
double outsideStepHeight(const Floor& floor, Vec2 from, Vec2 toward)
{
    if (const std::optional<double> top = deckTopAt(floor, toward.x, toward.y)) return *top;
    const Vec2 way{toward.x - from.x, toward.y - from.y};
    if (std::hypot(way.x, way.y) < 1e-9) return 0.0;
    double height = 0.0;
    double nearest = std::numeric_limits<double>::infinity();
    for (const Deck& deck : floor.decks) {
        const std::optional<double> t = firstMeeting(from, way, outlineOf(deck));
        if (t && *t < nearest) {
            nearest = *t;
            height = deck.top;
        }
    }
    for (const Opening& opening : floor.openings) {
        if (opening.type != OpeningType::Door) continue;
        const OpeningPlacement placement = openingPlacement(floor, opening);
        if (!placement.valid) continue;
        const std::optional<double> t = firstMeeting(from, way, placement.footprint);
        if (t && *t < nearest) {
            nearest = *t;
            height = opening.sill;
        }
    }
    return height;
}

}

#pragma once

#include "plynth/core/Geometry.h"
#include "plynth/core/Plan.h"

#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

namespace plynth::site {

// Shared by the site checks (Site.cpp) and the site part maker: a boundary's line as it is built, and where a
// distance along it lies.

inline constexpr double kSamePoint = 1e-6;           // metres; closer points count as one
inline constexpr double kOnRunSlack = 1e-6;          // metres; how far a gate may reach past its straight piece
inline constexpr double kMinFoundationStep = 0.005;  // metres; the band stands at least this far out of the wall face

// A boundary's line on the plan: its points without repeats, whether it closes, where each straight piece starts
// along it, and its whole length. Piece i runs from points[i] to points[(i + 1) % size].
struct BoundaryLine {
    std::vector<Vec2> points;
    bool closed = false;
    std::vector<double> starts;
    std::vector<double> lengths;
    double length = 0.0;
};

// Works out a boundary's line: points closer than kSamePoint to the one before are dropped, and a last point on
// the first closes it. Empty points when a point is not a finite number.
inline BoundaryLine boundaryLineOf(const std::vector<PlanXY>& input, bool closed)
{
    BoundaryLine line;
    for (const PlanXY& p : input) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) return {};
        const Vec2 v{p.x, p.y};
        if (line.points.empty() || distance(line.points.back(), v) >= kSamePoint) line.points.push_back(v);
    }
    line.closed = closed;
    if (line.points.size() >= 3 && distance(line.points.front(), line.points.back()) < kSamePoint) {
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

// The same for a boundary.
inline BoundaryLine boundaryLineOf(const SiteBoundary& boundary)
{
    return boundaryLineOf(boundary.points, boundary.closed);
}

// The straight piece that holds the stretch from one distance to another along the line, or empty when the
// stretch reaches past the line's ends or round a corner.
inline std::optional<std::size_t> pieceHolding(const BoundaryLine& line, double from, double to)
{
    if (!std::isfinite(from) || !std::isfinite(to) || from > to) return std::nullopt;
    for (std::size_t i = 0; i < line.starts.size(); ++i) {
        if (from >= line.starts[i] - kOnRunSlack && to <= line.starts[i] + line.lengths[i] + kOnRunSlack) return i;
    }
    return std::nullopt;
}

// The plan point at a distance along the line. On a closed line the distance goes round as often as it needs.
inline Vec2 pointAlong(const BoundaryLine& line, double s)
{
    const std::size_t n = line.points.size();
    if (n == 0) return {};
    if (line.starts.empty() || line.length <= 0.0) return line.points.front();
    if (line.closed) {
        s = std::fmod(s, line.length);
        if (s < 0.0) s += line.length;
    }
    s = std::fmax(0.0, std::fmin(s, line.length));
    for (std::size_t i = 0; i < line.starts.size(); ++i) {
        const double end = line.starts[i] + line.lengths[i];
        if (s <= end || i + 1 == line.starts.size()) {
            const Vec2 a = line.points[i];
            const Vec2 b = line.points[(i + 1) % n];
            const double t = line.lengths[i] > 0.0 ? std::fmin(1.0, std::fmax(0.0, (s - line.starts[i]) / line.lengths[i])) : 0.0;
            return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
        }
    }
    return line.points.back();
}

// The plan points of the stretch from one distance to another along the line, corners included. On a closed
// line to may pass the line's length, so a stretch can run on through the first point.
inline std::vector<Vec2> stretchPoints(const BoundaryLine& line, double from, double to)
{
    std::vector<Vec2> out;
    const std::size_t n = line.points.size();
    if (n < 2 || !(to - from > kSamePoint)) return out;
    out.push_back(pointAlong(line, from));
    const std::size_t corners = line.closed ? 2 * n : n;
    for (std::size_t k = 0; k < corners; ++k) {
        const double at = line.closed ? line.starts[k % n] + static_cast<double>(k / n) * line.length
                                      : (k < line.starts.size() ? line.starts[k] : line.length);
        if (at > from + kSamePoint && at < to - kSamePoint) out.push_back(line.points[k % n]);
    }
    out.push_back(pointAlong(line, to));
    return out;
}

}

#pragma once

#include "plynth/core/Geometry.h"
#include "plynth/core/Plan.h"
#include "plynth/core/WallGeometry.h"

#include "SiteSupport.h"
#include "parts/PartRings.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace plynth::parts {

// What a cladding zone covers on the plan: the strip from the face of its wall to the front of the cladding, along the
// stretch of the wall it is on. Empty when the zone lies off the wall or the wall has no length. With roundCorners, a
// strip that reaches an end of the wall goes on past it, as the cladding does round an outside corner.
inline Clipper2Lib::PathD claddingStrip(const WallCurve& curve, const Wall& wall, const CladdingZone& zone, bool roundCorners = false)
{
    if (!curve.valid || !(curve.length > 0.0) || zone.depth <= 0.0) return {};
    const double side = zone.side == WallSide::Right ? 1.0 : -1.0;
    const double from = std::clamp(zone.start, 0.0, curve.length);
    const double to = std::clamp(zone.end, 0.0, curve.length);
    if (to - from <= 1e-6) return {};
    const int steps = curve.curved ? std::max(2, static_cast<int>(std::ceil((to - from) / 0.25))) : 1;
    const double face = wall.thickness / 2.0;
    const double front = face + zone.depth;
    std::vector<Vec2> near;
    std::vector<Vec2> far;
    for (int i = 0; i <= steps; ++i) {
        const double at = from + (to - from) * i / steps;
        const Vec2 along = tangentAlong(curve, at);
        const Vec2 right = rightOf(along);
        Vec2 centre = pointAlong(curve, at);
        if (roundCorners && i == 0 && from <= 1e-6) centre = {centre.x - along.x * front, centre.y - along.y * front};
        if (roundCorners && i == steps && to >= curve.length - 1e-6) centre = {centre.x + along.x * front, centre.y + along.y * front};
        near.push_back({centre.x + right.x * side * face, centre.y + right.y * side * face});
        far.push_back({centre.x + right.x * side * front, centre.y + right.y * side * front});
    }
    std::vector<Vec2> ring = near;
    ring.insert(ring.end(), far.rbegin(), far.rend());
    return leftPath(detail::withoutRepeats(ring));
}

}

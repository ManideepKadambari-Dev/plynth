#pragma once

#include "plynth/core/Decals.h"
#include "plynth/core/Geometry.h"
#include "plynth/core/Plan.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <cmath>
#include <optional>

// Helpers the decal rules share.
namespace plynth::decals {

// A wall decal of an entry on one side of a wall, centred at a distance along the wall and a height.
inline Decal wallDecalAt(const DecalEntry& entry, const Floor& floor, const Wall& wall, WallSide side, double along,
                         double z, double width, double height, double rotation)
{
    const WallCurve curve = wallCurve(floor, wall);
    const Vec2 at = pointAlong(curve, std::clamp(along, 0.0, curve.length));
    Decal decal;
    decal.decal = std::string(entry.id());
    decal.surface = DecalSurface::Wall;
    decal.wall = wall.id;
    decal.side = side;
    decal.x = at.x;
    decal.y = at.y;
    decal.z = z;
    decal.width = width;
    decal.height = height;
    decal.rotation = rotation;
    return decal;
}

// Says whether a stretch of a wall, centred along it with a half width, meets an opening of the wall whose sill is below
// the given height.
inline bool meetsOpening(const Floor& floor, const Wall& wall, double along, double halfWidth, double reachesUp)
{
    for (const Opening& opening : floor.openings) {
        if (opening.wall != wall.id || opening.sill >= reachesUp) continue;
        if (std::fabs(opening.offset - along) < opening.width / 2.0 + halfWidth) return true;
    }
    return false;
}

}

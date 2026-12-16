#pragma once

#include "plynth/core/Geometry.h"
#include "plynth/core/Items.h"
#include "plynth/core/Openings.h"
#include "plynth/core/Plan.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <vector>

namespace plynth::detail {

// How far a move by delta slides along a wall: the part of delta that runs along the wall's direction at a place on it.
inline double alongWall(const Floor& floor, const Wall& wall, double at, Vec2 delta)
{
    const WallCurve curve = wallCurve(floor, wall);
    if (!curve.valid) return 0.0;
    const Vec2 tangent = tangentAlong(curve, std::clamp(at, 0.0, curve.length));
    return tangent.x * delta.x + tangent.y * delta.y;
}

// Shifts a span along a wall by shift, so it stays inside the wall. A span longer than the wall stays as it is.
inline void slideSpan(double& start, double& end, double shift, double length)
{
    const double lowest = -start;
    const double highest = length - end;
    if (highest < lowest) return;
    shift = std::clamp(shift, lowest, highest);
    start += shift;
    end += shift;
}

// Slides an opening along its wall by the part of delta that runs along it, kept inside the wall's free part.
inline void slideOpening(const Floor& floor, Opening& opening, Vec2 delta)
{
    const Wall* wall = findWall(floor, opening.wall);
    if (!wall) return;
    opening.offset += alongWall(floor, *wall, opening.offset, delta);
    opening = fitOpeningBox(floor, opening);
}

// Slides a wall item along its wall and puts it flush again. False when it has no valid wall on the floor.
inline bool slideWallItem(const Floor& floor, Item& item, Vec2 delta)
{
    const WallItemSpot spot = wallItemSpot(floor, item);
    if (!spot.valid) return false;
    const Wall* wall = findWall(floor, spot.wall);
    if (!wall) return false;
    const double next = spot.offset + alongWall(floor, *wall, spot.offset, delta);
    const ItemPose pose = wallItemPose(floor, *wall, spot.side, next, item.size);
    if (!pose.status.ok()) return false;
    item.x = pose.position.x;
    item.y = pose.position.y;
    item.rotation = pose.rotation;
    return true;
}

// Slides an optional span along a wall. A span with no start or no end is the whole wall and stays.
inline void slideOptionalSpan(const Floor& floor, const Wall& wall, std::optional<double>& start, std::optional<double>& end,
                              Vec2 delta)
{
    if (!start || !end) return;
    double s = *start;
    double e = *end;
    slideSpan(s, e, alongWall(floor, wall, (s + e) / 2.0, delta), wallLength(floor, wall));
    start = s;
    end = e;
}

// Moves every position of a list by delta.
inline void shiftPoints(std::vector<PlanXY>& points, Vec2 delta)
{
    for (PlanXY& p : points) {
        p.x += delta.x;
        p.y += delta.y;
    }
}

}

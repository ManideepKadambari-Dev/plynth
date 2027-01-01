#pragma once

#include "plynth/core/Geometry.h"
#include "plynth/core/Roofs.h"
#include "plynth/core/Storeys.h"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace plynth::parts {

// The roof sections of the floor below a floor. A roof stands on the slab the floor stands on, so it reaches
// kRoofThickness up beside the floor's walls.
inline std::vector<PlanArea> roofsBelow(const Plan& plan, std::size_t floorIndex)
{
    return floorIndex > 0 ? roofSectionAreas(plan, floorIndex - 1) : std::vector<PlanArea>{};
}

// Says whether a point of the plan lies in one of the areas and not in a hole of it.
inline bool inAnyArea(Vec2 p, const std::vector<PlanArea>& areas)
{
    return std::any_of(areas.begin(), areas.end(), [&](const PlanArea& area) {
        if (area.outline.size() < 3 || !insidePolygon(p, area.outline)) return false;
        return std::none_of(area.holes.begin(), area.holes.end(),
                            [&](const std::vector<Vec2>& h) { return h.size() >= 3 && insidePolygon(p, h); });
    });
}

}

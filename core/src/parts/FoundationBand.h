#pragma once

#include "plynth/core/BuildGeometry.h"
#include "plynth/core/FinishSettings.h"
#include "plynth/core/Plan.h"
#include "plynth/core/Storeys.h"

#include "SiteSupport.h"
#include "parts/PartRings.h"

#include <algorithm>
#include <vector>

namespace plynth::parts {

inline constexpr double kDoorwayCutMargin = 0.05; // metres a doorway cut reaches past the band on each side

// The outlines of a floor's footprint without its holes, so the band follows only the outside of the building.
inline Clipper2Lib::PathsD outerOutlines(const Floor& floor)
{
    Clipper2Lib::PathsD out;
    for (const PlanArea& area : floorFootprint(floor)) out.push_back(leftPath(area.outline));
    return out;
}

// A box on the plan across the wall where a door or plain opening meets the ground, reaching reach past the
// wall's centre line on each side and wider past each jamb by beside.
inline Clipper2Lib::PathD doorwayCut(const OpeningBuild& opening, double reach, double beside = 0.0)
{
    const Vec2 c = opening.centre;
    const double half = opening.width / 2.0 + beside;
    const Vec2 t{opening.tangent.x * half, opening.tangent.y * half};
    const Vec2 r{opening.right.x * reach, opening.right.y * reach};
    const std::vector<Vec2> world{{c.x - t.x - r.x, c.y - t.y - r.y},
                                  {c.x + t.x - r.x, c.y + t.y - r.y},
                                  {c.x + t.x + r.x, c.y + t.y + r.y},
                                  {c.x - t.x + r.x, c.y - t.y + r.y}};
    std::vector<Vec2> plan;
    for (const Vec2& p : world) plan.push_back(planToWorld(p));
    return leftPath(plan);
}

// How far the band stands out of the outer wall faces.
inline double foundationStep(const Foundation& foundation)
{
    return std::max(foundation.stepOut, site::kMinFoundationStep);
}

// The foundation band of a floor on the plan: its footprint's outside grown by the step, less the footprint and
// the doorways at floor level. With the project's trim given, a doorway whose door has a casing (Trim.h) is cut wider
// by the casing's width on each side, so the casing reaches the ground beside the band instead of standing in it.
// Empty when the floor has no footprint.
inline Clipper2Lib::PathsD foundationBandPaths(const Foundation& foundation, const Floor& floor, double level,
                                               const TrimSettings* trim = nullptr)
{
    const Clipper2Lib::PathsD outlines = outerOutlines(floor);
    if (outlines.empty()) return {};
    const double step = foundationStep(foundation);
    const Clipper2Lib::PathsD grown = offsetByTurning(outlines, step);
    Clipper2Lib::PathsD cutters = outlines;
    for (const Opening& opening : floor.openings) {
        if (opening.type == OpeningType::Window || opening.sill > 1e-6) continue;
        const OpeningBuildResult built = openingBuild(floor, opening, level);
        if (!built.status.ok()) continue;
        const bool casing = trim && opening.type == OpeningType::Door && opening.trim.casing.value_or(trim->casing.enabled);
        cutters.push_back(doorwayCut(built.opening, built.opening.thickness / 2.0 + step + kDoorwayCutMargin,
                                     casing ? trim->casing.height : 0.0));
    }
    return clipAndTidy(Clipper2Lib::ClipType::Difference, grown, cutters);
}

}

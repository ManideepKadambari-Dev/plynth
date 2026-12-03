#include "plynth/core/BelowGround.h"

#include "plynth/core/Geometry.h"
#include "plynth/core/Stairs.h"
#include "plynth/core/Storeys.h"
#include "plynth/core/WallGeometry.h"

#include "commands/CommandSupport.h"
#include "parts/PartRings.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace plynth {

namespace {

// Says whether a number is finite and from low to high, allowing for rounding.
bool inRange(double v, double low, double high)
{
    return std::isfinite(v) && v >= low - 1e-9 && v <= high + 1e-9;
}

// A refusal with where made from path and a field name, or without one when path is empty.
Status refuse(const std::string& message, const std::string& path, const char* field)
{
    return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + "/" + field);
}

// Says whether a position is inside a ring.
bool inRing(Vec2 position, const std::vector<Vec2>& ring)
{
    return ring.size() >= 3 && insidePolygon(position, ring);
}

// Says whether a position is inside the outer ring of one of the areas. A hole of the footprint counts as inside:
// it is open air above the floor, not earth.
bool inFootprint(Vec2 position, const std::vector<PlanArea>& areas)
{
    return std::any_of(areas.begin(), areas.end(), [&](const PlanArea& area) { return inRing(position, area.outline); });
}

}

// Checks the values of a light well.
Status checkLightWellValues(const LightWell& well, const std::string& path)
{
    for (const PlanXY& p : well.outline) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
            return refuse("The light well outline points must be finite numbers.", path, "outline");
        }
    }
    if (well.outline.size() < 3) return refuse("A light well outline needs at least three points.", path, "outline");
    double twice = 0.0;
    for (std::size_t i = 0; i < well.outline.size(); ++i) {
        const PlanXY& a = well.outline[i];
        const PlanXY& b = well.outline[(i + 1) % well.outline.size()];
        twice += a.x * b.y - b.x * a.y;
    }
    if (!(std::fabs(twice) / 2.0 > 0.01)) {
        return refuse("The light well outline must enclose more than 0.01 square metres.", path, "outline");
    }
    if (well.depth && !inRange(*well.depth, kMinLightWellDepth, kMaxLightWellDepth)) {
        return refuse("The light well depth must be from 0.2 to 30 metres.", path, "depth");
    }
    if (!inRange(well.wallThickness, kMinLightWellWall, kMaxLightWellWall)) {
        return refuse("The light well wall thickness must be from 0.05 to 1 metre.", path, "wall_thickness");
    }
    if (well.material && !detail::isMaterialName(*well.material)) {
        return refuse("The material \"" + *well.material + "\" is not a valid name.", path, "material");
    }
    return {};
}

// Checks the values of a light well and that its outline does not cross itself.
Status checkLightWell(const LightWell& well, const Plan&, const Floor&)
{
    if (const Status s = checkLightWellValues(well, {}); !s.ok()) return s;
    if (!parts::simpleOutline(parts::pointsOf(well.outline))) {
        return fail(ErrorCode::InvalidValue, "The light well outline must not cross itself.");
    }
    return {};
}

// Says whether a floor lies below the ground level floor.
bool floorBelowGround(const Plan& plan, const Floor& floor)
{
    if (plan.floors.empty()) return false;
    const std::optional<std::size_t> here = floorIndex(plan, floor.id);
    const std::optional<std::size_t> ground = floorIndex(plan, groundLevelFloor(plan).id);
    return here && ground && *here < *ground;
}

// Finds the problems of the light wells of a floor.
std::vector<BelowGroundProblem> lightWellProblems(const Plan& plan, const Floor& floor)
{
    std::vector<BelowGroundProblem> out;
    const bool below = floorBelowGround(plan, floor);
    for (const LightWell& well : floor.lightWells) {
        if (!checkLightWell(well, plan, floor).ok()) {
            out.push_back({well.id, "light_well_outline_invalid", true,
                           "Light well " + well.id + " has an outline that crosses itself or has no area, so it is left out."});
            continue;
        }
        if (!below) {
            out.push_back({well.id, "light_well_not_below_ground", false,
                           "Light well " + well.id + " is on " + floor.name + ", which is not below ground level, so it is left out."});
        }
    }
    return out;
}

// The light wells that are built.
std::vector<const LightWell*> builtLightWells(const Plan& plan, const Floor& floor)
{
    std::vector<const LightWell*> out;
    if (!floorBelowGround(plan, floor)) return out;
    for (const LightWell& well : floor.lightWells) {
        if (checkLightWell(well, plan, floor).ok()) out.push_back(&well);
    }
    return out;
}

// Finds the openings that look onto earth.
std::vector<BelowGroundProblem> belowGroundOpeningProblems(const Plan& plan, const Floor& floor)
{
    std::vector<BelowGroundProblem> out;
    if (!floorBelowGround(plan, floor) || floor.openings.empty()) return out;
    const std::vector<PlanArea> footprint = floorFootprint(floor);
    if (footprint.empty()) return out;

    // Where a probe may land and still look onto open air: a light well, or a stair or ramp of this floor.
    std::vector<std::vector<Vec2>> open;
    for (const LightWell* well : builtLightWells(plan, floor)) open.push_back(parts::pointsOf(well->outline));
    for (const Stair& stair : stairsOnFloor(plan, floor)) {
        const StairLayout layout = stairLayout(plan, floor, stair);
        if (layout.status.ok() && layout.footprint.size() >= 3) open.push_back(layout.footprint);
    }

    for (const Opening& opening : floor.openings) {
        const Wall* wall = findWall(floor, opening.wall);
        if (!wall) continue;
        const WallCurve curve = wallCurve(floor, *wall);
        if (!curve.valid || !(curve.length > 0.0)) continue;
        const double at = std::clamp(opening.offset, 0.0, curve.length);
        const Vec2 centre = pointAlong(curve, at);
        const Vec2 right = rightOf(tangentAlong(curve, at));
        const double reach = wall->thickness / 2.0 + kBelowGroundProbe;
        for (const double side : {1.0, -1.0}) {
            const Vec2 probe{centre.x + right.x * side * reach, centre.y + right.y * side * reach};
            if (inFootprint(probe, footprint)) continue;
            const bool onOpenAir =
                std::any_of(open.begin(), open.end(), [&](const std::vector<Vec2>& ring) { return inRing(probe, ring); });
            if (onOpenAir) continue;
            out.push_back({opening.id, "opening_below_ground", false,
                           "Opening " + opening.id + " on " + floor.name +
                               " has the ground against its outside face. Move it to an inner wall or dig a light well in front of it."});
            break;
        }
    }
    return out;
}

// The floor below, for a stair marked down.
const Floor* stairDownTarget(const Plan& plan, const Floor& floor, const Stair& stair)
{
    if (!stair.down) return nullptr;
    return floorBelow(plan, floor.id);
}

// Where the pit floor of a light well is.
double lightWellBottom(const LightWell& well, double level)
{
    return well.depth ? -*well.depth : level;
}

}

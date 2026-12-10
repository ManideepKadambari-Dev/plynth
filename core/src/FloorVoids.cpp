#include "plynth/core/FloorVoids.h"

#include "plynth/core/DoubleHeight.h"
#include "plynth/core/Geometry.h"
#include "plynth/core/Railings.h"
#include "plynth/core/Storeys.h"

#include "ClipperInclude.h"
#include "FloorVoidSupport.h"
#include "commands/CommandSupport.h"
#include "parts/PartRings.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace plynth {

namespace {

constexpr double kMinVoidArea = 0.01;      // square metres
constexpr double kOutsideTolerance = 1e-4; // square metres of a void that may lie outside its floor by rounding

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

// How much of a plan outline lies outside a floor's footprint, square metres.
double areaOutside(const std::vector<Vec2>& outline, const Floor& floor)
{
    const Clipper2Lib::PathsD subject{parts::leftPath(outline)};
    Clipper2Lib::PathsD footprint;
    for (const PlanArea& area : floorFootprint(floor)) {
        footprint.push_back(parts::leftPath(area.outline));
        for (const std::vector<Vec2>& hole : area.holes) footprint.push_back(parts::rightPath(hole));
    }
    if (footprint.empty()) return std::fabs(signedArea(outline));
    const Clipper2Lib::PathsD outside = Clipper2Lib::Difference(subject, footprint, Clipper2Lib::FillRule::NonZero, 8);
    return std::fabs(Clipper2Lib::Area(outside));
}

// A problem of a void the build reports.
BuildProblem voidProblem(const Floor& floor, const FloorVoid& floorVoid, const char* code, BuildSeverity severity,
                         std::string message)
{
    BuildProblem p;
    p.code = code;
    p.severity = severity;
    p.message = std::move(message);
    p.floor = floor.id;
    p.object = floorVoid.id;
    p.step = std::string(kCheckStep);
    return p;
}

// Says whether a void's values are good and its outline does not cross itself.
bool buildable(const FloorVoid& floorVoid)
{
    return checkFloorVoidValues(floorVoid, std::string()).ok() && parts::simpleOutline(parts::pointsOf(floorVoid.outline));
}

// The index of the floor a void drawn on the floor at index runs up to. Empty when toFloor is gone or not above.
std::optional<std::size_t> topIndex(const Plan& plan, std::size_t index, const FloorVoid& floorVoid)
{
    if (!floorVoid.toFloor) return index;
    const std::optional<std::size_t> top = floorIndex(plan, *floorVoid.toFloor);
    if (!top || *top <= index) return std::nullopt;
    return top;
}

// A void's outline as a world hole for room floors and ceilings: anticlockwise, like a stair's hole.
WorldPolygon roomHole(const std::vector<Vec2>& plan)
{
    WorldPolygon hole;
    for (const Vec2& p : plan) hole.outline.push_back(planToWorld(p));
    if (signedArea(hole.outline) < 0.0) std::reverse(hole.outline.begin(), hole.outline.end());
    return hole;
}

// A void's outline as a world hole for the slab. slabBuild turns it back into plan coordinates point by point, so it
// runs the way that turns left on the plan, as stair holes do there, and overlapping holes unite instead of cancelling.
WorldPolygon slabHole(std::vector<Vec2> plan)
{
    if (signedArea(plan) < 0.0) std::reverse(plan.begin(), plan.end());
    WorldPolygon hole;
    for (const Vec2& p : plan) hole.outline.push_back(planToWorld(p));
    return hole;
}

}

namespace floorvoid {

// The floors a void opens, or none when it is not built.
std::optional<Span> voidSpan(const Plan& plan, std::size_t index, const FloorVoid& floorVoid)
{
    if (index == 0 || index >= plan.floors.size() || !buildable(floorVoid)) return std::nullopt;
    const std::optional<std::size_t> top = topIndex(plan, index, floorVoid);
    return Span{index, top ? *top : index};
}

// The railing style a void's rails use.
const RailingStyle* voidRailingStyle(const FloorVoid& floorVoid)
{
    for (const std::string_view id : {std::string_view(floorVoid.railingStyle), std::string_view("glass"), std::string_view("posts_rails")}) {
        if (const RailingStyle* style = findRailingStyle(id)) return style;
    }
    return nullptr;
}

// The problems of the voids drawn on one floor.
std::vector<BuildProblem> voidProblems(const Plan& plan, const Floor& floor)
{
    std::vector<BuildProblem> out;
    const std::optional<std::size_t> index = floorIndex(plan, floor.id);
    if (!index) return out;
    for (const FloorVoid& v : floor.voids) {
        if (!buildable(v)) {
            out.push_back(voidProblem(floor, v, "void_outline_invalid", BuildSeverity::Error,
                                      "Floor void " + v.id + " has an outline that crosses itself or has no area, so it is left out."));
            continue;
        }
        if (*index == 0) {
            out.push_back(voidProblem(floor, v, "void_on_lowest_floor", BuildSeverity::Warning,
                                      "Floor void " + v.id + " is on " + floor.name +
                                          ", the lowest floor, which has nothing below it to open into, so it is left out."));
            continue;
        }
        if (v.toFloor && !topIndex(plan, *index, v)) {
            out.push_back(voidProblem(floor, v, "void_floor_missing", BuildSeverity::Warning,
                                      "Floor void " + v.id + " runs up to " + *v.toFloor + ", which is not a floor above " +
                                          floor.name + ", so it opens " + floor.name + " only."));
        }
        if (v.railing && !findRailingStyle(v.railingStyle)) {
            out.push_back(voidProblem(floor, v, "void_railing_style_unknown", BuildSeverity::Warning,
                                      "Floor void " + v.id + " uses the railing style " + v.railingStyle +
                                          ", which is not known, so glass rails are built."));
        }
    }
    return out;
}

}

// Checks a void's own values.
Status checkFloorVoidValues(const FloorVoid& floorVoid, const std::string& path)
{
    for (const PlanXY& p : floorVoid.outline) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) return refuse("The void outline points must be finite numbers.", path, "outline");
    }
    if (floorVoid.outline.size() < 3) return refuse("A void outline needs at least three points.", path, "outline");
    if (!(std::fabs(signedArea(parts::pointsOf(floorVoid.outline))) > kMinVoidArea)) {
        return refuse("The void outline must enclose more than 0.01 square metres.", path, "outline");
    }
    if (!detail::isWellFormedName(floorVoid.railingStyle)) {
        return refuse("The void railing style is not a valid name.", path, "railing_style");
    }
    if (!inRange(floorVoid.railingHeight, kMinDrawnRailingHeight, kMaxDrawnRailingHeight)) {
        return refuse("The void railing height must be from 0.3 to 3 metres.", path, "railing_height");
    }
    if (floorVoid.railingMaterial && !detail::isMaterialName(*floorVoid.railingMaterial)) {
        return refuse("The material \"" + *floorVoid.railingMaterial + "\" is not a valid name.", path, "railing_material");
    }
    if (floorVoid.glassMaterial && !detail::isMaterialName(*floorVoid.glassMaterial)) {
        return refuse("The material \"" + *floorVoid.glassMaterial + "\" is not a valid name.", path, "glass_material");
    }
    return {};
}

// Checks a void against its plan and floor: simple outline inside the floor, a floor below, toFloor above, and a
// known railing style at a height it can be built at.
Status checkFloorVoid(const FloorVoid& floorVoid, const Plan& plan, const Floor& floor)
{
    if (const Status s = checkFloorVoidValues(floorVoid, std::string()); !s.ok()) return s;
    const std::vector<Vec2> outline = parts::pointsOf(floorVoid.outline);
    if (!parts::simpleOutline(outline)) return fail(ErrorCode::InvalidValue, "The void outline must not cross itself.");
    const std::optional<std::size_t> index = floorIndex(plan, floor.id);
    if (!index) return fail(ErrorCode::NotFound, "There is no floor " + floor.id + ".");
    if (*index == 0) {
        return fail(ErrorCode::InvalidValue,
                    floor.name + " is the lowest floor, so a void there has nothing below it to open into. Draw it on the floor above.");
    }
    if (areaOutside(outline, floor) > kOutsideTolerance) {
        return fail(ErrorCode::InvalidValue, "The void outline must lie inside the rooms and walls of " + floor.name + ".");
    }
    if (floorVoid.toFloor) {
        if (!findFloor(plan, *floorVoid.toFloor)) return fail(ErrorCode::NotFound, "There is no floor " + *floorVoid.toFloor + ".");
        if (!topIndex(plan, *index, floorVoid)) {
            return fail(ErrorCode::InvalidValue, "The void must run up to a floor above " + floor.name + ".");
        }
    }
    if (floorVoid.railing) {
        const RailingStyle* style = findRailingStyle(floorVoid.railingStyle);
        if (!style) return fail(ErrorCode::InvalidValue, "There is no railing style " + floorVoid.railingStyle + ".");
        if (!inRange(floorVoid.railingHeight, style->minHeight(), style->maxHeight())) {
            return fail(ErrorCode::InvalidValue, "The " + std::string(style->name()) + " railing style cannot be built at that height.");
        }
    }
    return {};
}

// The holes every void of the plan cuts on one floor: in the floor of each floor it opens, and in the ceiling and the
// slab under each of those.
FloorVoidHoles floorVoidHoles(const Plan& plan, std::size_t floorIndex, const std::vector<double>& levels)
{
    (void)levels;
    FloorVoidHoles out;
    for (std::size_t i = 0; i < plan.floors.size(); ++i) {
        for (const FloorVoid& v : plan.floors[i].voids) {
            const std::optional<floorvoid::Span> span = floorvoid::voidSpan(plan, i, v);
            if (!span) continue;
            const std::vector<Vec2> outline = parts::pointsOf(v.outline);
            if (floorIndex >= span->bottom && floorIndex <= span->top) out.floorHoles.push_back(roomHole(outline));
            if (isDoubleHeightVoid(v)) {
                // The room below owns the ceiling it rises to, so its ceiling stays; the ceiling of the floor above is cut.
                if (floorIndex == span->bottom) out.ceilingHoles.push_back(roomHole(outline));
                if (floorIndex + 1 == span->bottom) out.slabHoles.push_back(slabHole(outline));
                continue;
            }
            if (floorIndex + 1 >= span->bottom && floorIndex + 1 <= span->top) {
                out.ceilingHoles.push_back(roomHole(outline));
                out.slabHoles.push_back(slabHole(outline));
            }
        }
    }
    return out;
}

}

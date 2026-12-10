#include "plynth/core/Stairs.h"

#include "plynth/core/BelowGround.h"
#include "plynth/core/Decks.h"
#include "plynth/core/Openings.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/SplitLevels.h"
#include "plynth/core/StairAssets.h"
#include "plynth/core/Storeys.h"
#include "plynth/core/WallGeometry.h"
#include "plynth/core/commands/GroundCommands.h"

#include "ClipperInclude.h"
#include "StairAssetCheck.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <mutex>
#include <numbers>

namespace plynth {

namespace {

constexpr int kClipperPrecision = 8;
constexpr double kCollinearTolerance = 1e-9;
constexpr double kOverlapTolerance = 1e-4; // square metres

// The registry: every stair type ever registered. Built as a function local static so that registering from
// namespace scope objects works in any start up order.
struct Registry {
    std::mutex mutex;
    std::vector<std::unique_ptr<StairType>> types;
};

// The one registry.
Registry& registry()
{
    static Registry instance;
    return instance;
}

// Says whether text is a well formed type id: lower case letters, digits and "_", starting with a letter.
bool wellFormedTypeId(std::string_view id)
{
    if (id.empty() || id.size() > 64) return false;
    if (id.front() < 'a' || id.front() > 'z') return false;
    for (char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

// The known type ids as one text, for messages.
std::string knownTypeIds()
{
    std::string known;
    for (const StairType* t : allStairTypes()) {
        if (!known.empty()) known += ", ";
        known += std::string(t->id());
    }
    return known;
}

// Says whether a text is a catalog name: letters, digits, "_" and "-", at most 128 characters.
bool wellFormedName(const std::string& name)
{
    if (name.empty() || name.size() > 128) return false;
    for (char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

// Drops points that repeat or lie on the straight line between their neighbours.
std::vector<Vec2> withoutStraightPoints(std::vector<Vec2> points)
{
    bool changed = true;
    while (changed && points.size() > 3) {
        changed = false;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const Vec2 prev = points[(i + points.size() - 1) % points.size()];
            const Vec2 here = points[i];
            const Vec2 next = points[(i + 1) % points.size()];
            const double cross = (here.x - prev.x) * (next.y - here.y) - (here.y - prev.y) * (next.x - here.x);
            if (std::fabs(cross) <= kCollinearTolerance) {
                points.erase(points.begin() + static_cast<std::ptrdiff_t>(i));
                changed = true;
                break;
            }
        }
    }
    return points;
}

// The outer outline of the union of the step outlines, with a positive signedArea.
std::vector<Vec2> unionOutline(const std::vector<StairStep>& steps)
{
    Clipper2Lib::PathsD all;
    for (const StairStep& step : steps) {
        Clipper2Lib::PathD path;
        for (const Vec2& p : step.outline) path.emplace_back(p.x, p.y);
        all.push_back(std::move(path));
    }
    const Clipper2Lib::PathsD joined = Clipper2Lib::Union(all, Clipper2Lib::FillRule::NonZero, kClipperPrecision);
    std::vector<Vec2> best;
    double bestArea = 0.0;
    for (const Clipper2Lib::PathD& path : joined) {
        std::vector<Vec2> points;
        for (const Clipper2Lib::PointD& p : path) points.push_back({p.x, p.y});
        const double area = std::fabs(signedArea(points));
        if (points.size() >= 3 && area > bestArea) {
            bestArea = area;
            best = std::move(points);
        }
    }
    best = withoutStraightPoints(std::move(best));
    if (!best.empty() && signedArea(best) < 0.0) std::reverse(best.begin(), best.end());
    return best;
}

// A stair's name for messages.
std::string stairLabel(const Stair& stair)
{
    return stair.id.empty() ? std::string("This stair") : "Stair " + stair.id;
}

// The unit direction from one point to another; (0, 1) when they are the same point.
Vec2 directionBetween(Vec2 from, Vec2 to)
{
    const double length = distance(from, to);
    if (length < 1e-9) return {0.0, 1.0};
    return {(to.x - from.x) / length, (to.y - from.y) / length};
}

// A rectangle of the given width that starts at a point and runs a depth along a direction, in the stair's frame.
StairStep landingBox(Vec2 at, Vec2 direction, double depth, double width, double bottom, double top)
{
    const Vec2 side{-direction.y * width / 2.0, direction.x * width / 2.0};
    const Vec2 end{at.x + direction.x * depth, at.y + direction.y * depth};
    StairStep step;
    step.part = StairPart::Landing;
    step.outline = {{at.x + side.x, at.y + side.y}, {at.x - side.x, at.y - side.y}, {end.x - side.x, end.y - side.y},
                    {end.x + side.x, end.y + side.y}};
    if (signedArea(step.outline) < 0.0) std::reverse(step.outline.begin(), step.outline.end());
    step.bottom = bottom;
    step.top = top;
    return step;
}

// Says whether a stair can have landings: not a spiral, not a ramp, not an asset and not outside steps.
bool takesLandings(const Stair& stair)
{
    return stair.type != kSpiralStairId && stair.type != kRampStairId && !stair.asset && !stair.rise;
}

// Adds the end landing to the shape, moving the end of the walk line to its far edge. Returns the start landing,
// which the caller keeps out of the footprint.
std::optional<StairStep> addLandings(StairShape& shape, const Stair& stair, double rise, double slabThickness)
{
    std::optional<StairStep> start;
    if (!takesLandings(stair) || shape.walkLine.size() < 2) return start;
    if (stair.landingEnd && *stair.landingEnd > 0.0) {
        const Vec2 last = shape.walkLine.back();
        const Vec2 along = directionBetween(shape.walkLine[shape.walkLine.size() - 2], last);
        shape.steps.push_back(landingBox(last, along, *stair.landingEnd, stair.width, 0.0, rise));
        shape.walkLine.push_back({last.x + along.x * *stair.landingEnd, last.y + along.y * *stair.landingEnd});
    }
    if (stair.landingStart && *stair.landingStart > 0.0) {
        const Vec2 along = directionBetween(shape.walkLine[0], shape.walkLine[1]);
        const double depth = *stair.landingStart;
        start = landingBox({-along.x * depth, -along.y * depth}, along, depth, stair.width, -slabThickness, 0.0);
    }
    return start;
}

// The floors an extra flight of this stair stands on: every floor above the stair's floor and below its toFloor.
std::vector<std::size_t> flightFloors(const Plan& plan, std::size_t from, const Stair& stair)
{
    std::vector<std::size_t> out;
    if (!stair.toFloor || stair.rise) return out;
    const std::optional<std::size_t> to = floorIndex(plan, *stair.toFloor);
    if (!to) return out;
    for (std::size_t i = from + 1; i < *to; ++i) out.push_back(i);
    return out;
}

// The extra flight of a stair: the same stair with no toFloor.
Stair flightOf(const Stair& stair)
{
    Stair flight = stair;
    flight.toFloor.reset();
    return flight;
}

// The stair that stands on the floor below a stair marked down: the same stair, going up.
Stair downFlightOf(const Stair& stair)
{
    Stair flight = stair;
    flight.toFloor.reset();
    flight.down = false;
    return flight;
}

}

// The lower case name of a stair part.
std::string_view stairPartName(StairPart part)
{
    switch (part) {
    case StairPart::Step: return "step";
    case StairPart::Landing: return "landing";
    case StairPart::Column: return "column";
    }
    return "step";
}

// The stair part for a name.
std::optional<StairPart> stairPartFromName(std::string_view name)
{
    if (name == "step") return StairPart::Step;
    if (name == "landing") return StairPart::Landing;
    if (name == "column") return StairPart::Column;
    return std::nullopt;
}

// Adds a type unless its id is taken or malformed.
bool registerStairType(std::unique_ptr<StairType> type)
{
    if (!type || !wellFormedTypeId(type->id())) return false;
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    for (const auto& existing : r.types) {
        if (existing->id() == type->id()) return false;
    }
    r.types.push_back(std::move(type));
    return true;
}

StairTypeRegistrar::StairTypeRegistrar(std::unique_ptr<StairType> type)
{
    registerStairType(std::move(type));
}

// Finds a type by id.
const StairType* findStairType(std::string_view id)
{
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    for (const auto& type : r.types) {
        if (type->id() == id) return type.get();
    }
    return nullptr;
}

// Every type, sorted by sort key and then id.
std::vector<const StairType*> allStairTypes()
{
    Registry& r = registry();
    std::vector<const StairType*> out;
    {
        std::lock_guard lock(r.mutex);
        for (const auto& type : r.types) out.push_back(type.get());
    }
    std::sort(out.begin(), out.end(), [](const StairType* a, const StairType* b) {
        if (a->sortKey() != b->sortKey()) return a->sortKey() < b->sortKey();
        return a->id() < b->id();
    });
    return out;
}

// Checks the values a stair command would set.
Status checkStair(const Stair& stair)
{
    if (!findStairType(stair.type)) {
        return fail(ErrorCode::InvalidValue,
                    "The stair type \"" + stair.type + "\" is not known. Known types: " + knownTypeIds() + ".");
    }
    if (!(std::isfinite(stair.width) && stair.width >= kMinStairWidth && stair.width <= kMaxStairWidth)) {
        return fail(ErrorCode::InvalidValue, "The stair width must be from 0.6 to 6 metres.");
    }
    if (!(std::isfinite(stair.x) && std::isfinite(stair.y))) {
        return fail(ErrorCode::InvalidValue, "The stair position must be finite numbers.");
    }
    if (!(std::isfinite(stair.rotation) && stair.rotation >= 0.0 && stair.rotation < 360.0)) {
        return fail(ErrorCode::InvalidValue, "The stair rotation must be from 0 up to 360 degrees.");
    }
    if (stair.material && !wellFormedName(*stair.material)) {
        return fail(ErrorCode::InvalidValue, "The stair material \"" + *stair.material + "\" is not a valid name.");
    }
    if (stair.rise && !(std::isfinite(*stair.rise) && *stair.rise >= 0.1 - 1e-9 && *stair.rise <= 6.0 + 1e-9)) {
        return fail(ErrorCode::InvalidValue, "The stair rise must be from 0.1 to 6 metres.");
    }
    if (stair.down) {
        if (stair.rise) return fail(ErrorCode::InvalidValue, "A stair that goes down cannot also be outside steps (rise).");
        if (stair.toFloor) {
            return fail(ErrorCode::InvalidValue,
                        "A stair that goes down always reaches the floor below, so it cannot also name a floor it reaches (to_floor).");
        }
    }
    if (stair.toFloor) {
        if (stair.rise) return fail(ErrorCode::InvalidValue, "Outside steps cannot reach over several floors.");
        if (!wellFormedName(*stair.toFloor)) {
            return fail(ErrorCode::InvalidValue, "The floor the stair reaches, \"" + *stair.toFloor + "\", is not a valid name.");
        }
    }
    for (const std::optional<double>& landing : {stair.landingStart, stair.landingEnd}) {
        if (!landing) continue;
        if (!(std::isfinite(*landing) && *landing >= kMinStairLanding - 1e-9 && *landing <= kMaxStairLanding + 1e-9)) {
            return fail(ErrorCode::InvalidValue, "A stair landing must be from 0.6 to 3 metres deep.");
        }
        if (!takesLandings(stair)) {
            return fail(ErrorCode::InvalidValue,
                        "A spiral stair, a ramp, outside steps and a stair built from an asset cannot have landings.");
        }
    }
    return checkStairAssetValues(stair, {});
}

// Works out a stair on its floor, whether or not the plan holds it yet.
StairLayout previewStairLayout(const Plan& plan, const Floor& floor, const Stair& stair)
{
    StairLayout layout;
    layout.stair = stair.id;
    layout.fromFloor = floor.id;

    // A stair marked down stands on the floor below and climbs to this floor. Outside steps climb their own rise
    // and arrive on no floor.
    const Floor* base = &floor;
    if (stair.down) {
        const Floor* below = floorBelow(plan, floor.id);
        if (!below) {
            layout.status = fail(ErrorCode::InvalidValue, stairLabel(stair) + " has no floor below it.");
            return layout;
        }
        base = below;
        layout.fromFloor = below->id;
        layout.toFloor = floor.id;
    } else if (!stair.rise) {
        const Floor* above = floorAbove(plan, floor.id);
        if (!above) {
            layout.status = fail(ErrorCode::InvalidValue, stairLabel(stair) + " has no floor above it.");
            return layout;
        }
        layout.toFloor = above->id;
    } else if (!(std::isfinite(*stair.rise) && *stair.rise > 0.0)) {
        layout.status = fail(ErrorCode::InvalidValue, "The stair rise must be from 0.1 to 6 metres.");
        return layout;
    }

    const StairType* type = findStairType(stair.type);
    if (!type) {
        layout.status = fail(ErrorCode::InvalidValue,
                             "The stair type \"" + stair.type + "\" is not known. Known types: " + knownTypeIds() + ".");
        return layout;
    }
    if (!(std::isfinite(stair.width) && stair.width >= kMinStairWidth && stair.width <= kMaxStairWidth)) {
        layout.status = fail(ErrorCode::InvalidValue, "The stair width must be from 0.6 to 6 metres.");
        return layout;
    }

    StairInput input;
    // A stair that climbs from a room standing above or below its floor's level starts there and climbs the rest.
    const double startLevel = stair.rise ? 0.0 : levelAt(*base, {stair.x, stair.y});
    layout.startLevel = startLevel;
    input.rise = stair.rise ? *stair.rise : floorRise(*base) - startLevel;
    input.width = stair.width;
    input.turn = stair.turn;
    input.riserCount = std::max(2, static_cast<int>(std::ceil(input.rise / kMaxRiser - 1e-9)));
    input.riser = input.rise / input.riserCount;
    if (stair.asset && stair.type == kRampStairId) {
        layout.status = fail(ErrorCode::InvalidValue, "A ramp cannot use a stair asset.");
        return layout;
    }
    StairShape shape = stair.asset ? StairShape{} : type->shape(input);
    std::optional<StairStep> startLanding;
    if (!stair.asset && !stair.rise) startLanding = addLandings(shape, stair, input.rise, base->slabThickness);

    layout.rise = input.rise;
    layout.riserCount = input.riserCount;
    layout.riser = input.riser;

    // Frame to plan: climb is (0, 1) turned clockwise by the rotation, u runs to the right of it.
    const double r = stair.rotation * std::numbers::pi / 180.0;
    const Vec2 climb{-std::sin(r), std::cos(r)};
    const Vec2 right = rightOf(climb);
    const auto toPlan = [&](Vec2 p) {
        return Vec2{stair.x + p.y * climb.x + p.x * right.x, stair.y + p.y * climb.y + p.x * right.y};
    };

    if (stair.asset) {
        const StairAssetFrame frame = stairAssetFrame(stair);
        for (const Vec2& p : frame.footprint) layout.footprint.push_back(toPlan(p));
        if (signedArea(layout.footprint) < 0.0) std::reverse(layout.footprint.begin(), layout.footprint.end());
        for (const Vec2& p : frame.walkLine) layout.walkLine.push_back(toPlan(p));
        if (!layout.walkLine.empty()) layout.arrival = layout.walkLine.back();
        for (std::size_t i = 1; i < layout.walkLine.size(); ++i) {
            layout.length += distance(layout.walkLine[i - 1], layout.walkLine[i]);
        }
        return layout;
    }

    const auto stepToPlan = [&](const StairStep& source) {
        StairStep step = source;
        for (Vec2& p : step.outline) p = toPlan(p);
        // The change of frame is a mirror image, so the corners are turned round to stay positive.
        if (signedArea(step.outline) < 0.0) {
            std::reverse(step.outline.begin(), step.outline.end());
            std::reverse(step.slopedTop.begin(), step.slopedTop.end());
        }
        return step;
    };
    for (const StairStep& source : shape.steps) layout.steps.push_back(stepToPlan(source));
    for (const Vec2& p : shape.walkLine) layout.walkLine.push_back(toPlan(p));
    if (!layout.walkLine.empty()) layout.arrival = layout.walkLine.back();
    for (std::size_t i = 1; i < layout.walkLine.size(); ++i) {
        layout.length += distance(layout.walkLine[i - 1], layout.walkLine[i]);
    }
    layout.footprint = unionOutline(layout.steps);
    if (startLanding) layout.steps.push_back(stepToPlan(*startLanding));
    return layout;
}

// Works out a stair on its floor.
StairLayout stairLayout(const Plan& plan, const Floor& floor, const Stair& stair)
{
    return previewStairLayout(plan, floor, stair);
}

// The height of a step's top at a point: its top plane through three corners that are not in a line.
double stairStepTopAt(const StairStep& step, Vec2 point)
{
    const std::size_t n = step.outline.size();
    if (step.slopedTop.size() != n || n < 3) return step.top;
    const Vec2 a = step.outline[0];
    std::size_t bestB = 1;
    std::size_t bestC = 2;
    double best = 0.0;
    for (std::size_t i = 1; i < n; ++i) {
        for (std::size_t j = i + 1; j < n; ++j) {
            const Vec2 b = step.outline[i];
            const Vec2 c = step.outline[j];
            const double cross = std::fabs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));
            if (cross > best) {
                best = cross;
                bestB = i;
                bestC = j;
            }
        }
    }
    if (!(best > 1e-12)) return step.top;
    const Vec2 e1{step.outline[bestB].x - a.x, step.outline[bestB].y - a.y};
    const Vec2 e2{step.outline[bestC].x - a.x, step.outline[bestC].y - a.y};
    const Vec2 d{point.x - a.x, point.y - a.y};
    const double det = e1.x * e2.y - e1.y * e2.x;
    const double s = (d.x * e2.y - d.y * e2.x) / det;
    const double t = (e1.x * d.y - e1.y * d.x) / det;
    const double h0 = step.slopedTop[0];
    return h0 + s * (step.slopedTop[bestB] - h0) + t * (step.slopedTop[bestC] - h0);
}

// Says whether a layout has a sloped step.
bool isRampLayout(const StairLayout& layout)
{
    return std::any_of(layout.steps.begin(), layout.steps.end(), [](const StairStep& s) { return !s.slopedTop.empty(); });
}

// A ramp's rise over its length.
std::optional<double> rampSlope(const StairLayout& layout)
{
    if (!isRampLayout(layout) || !(layout.length > 1e-9)) return std::nullopt;
    return layout.rise / layout.length;
}

// The layouts of the stairs on the floor below that arrive at this floor.
std::vector<StairLayout> stairsArrivingAt(const Plan& plan, std::string_view floorId)
{
    std::vector<StairLayout> out;
    const Floor* below = floorBelow(plan, floorId);
    if (!below) return out;
    for (const Stair& stair : stairsOnFloor(plan, *below)) {
        if (stair.rise) continue;
        StairLayout layout = stairLayout(plan, *below, stair);
        if (layout.status.ok()) out.push_back(std::move(layout));
    }
    return out;
}

// The extra flights that stand on a floor.
std::vector<Stair> continuedStairs(const Plan& plan, const Floor& floor)
{
    std::vector<Stair> out;
    const std::optional<std::size_t> here = floorIndex(plan, floor.id);
    if (!here) return out;
    for (std::size_t i = 0; i < *here; ++i) {
        for (const Stair& stair : plan.floors[i].stairs) {
            const std::vector<std::size_t> floors = flightFloors(plan, i, stair);
            if (std::find(floors.begin(), floors.end(), *here) != floors.end()) out.push_back(flightOf(stair));
        }
    }
    if (*here + 1 < plan.floors.size()) {
        for (const Stair& stair : plan.floors[*here + 1].stairs) {
            if (stair.down) out.push_back(downFlightOf(stair));
        }
    }
    return out;
}

// The own stairs of a floor and its extra flights.
std::vector<Stair> stairsOnFloor(const Plan& plan, const Floor& floor)
{
    std::vector<Stair> out;
    for (const Stair& stair : floor.stairs) {
        if (!stair.down) out.push_back(stair);
    }
    for (Stair& flight : continuedStairs(plan, floor)) out.push_back(std::move(flight));
    return out;
}

// Says whether any stair has extra flights.
bool hasStairFlights(const Plan& plan)
{
    for (std::size_t i = 0; i < plan.floors.size(); ++i) {
        for (const Stair& stair : plan.floors[i].stairs) {
            if (stair.down || !flightFloors(plan, i, stair).empty()) return true;
        }
    }
    return false;
}

// A copy of the plan with the extra flights written in and no toFloor left.
Plan withStairFlights(const Plan& plan)
{
    bool anyName = false;
    for (const Floor& floor : plan.floors) {
        for (const Stair& stair : floor.stairs) anyName = anyName || stair.toFloor.has_value() || stair.down;
    }
    if (!anyName) return plan;
    Plan out = plan;
    for (std::size_t i = 0; i < plan.floors.size(); ++i) {
        for (const Stair& stair : plan.floors[i].stairs) {
            for (std::size_t at : flightFloors(plan, i, stair)) out.floors[at].stairs.push_back(flightOf(stair));
            if (stair.down && i > 0) out.floors[i - 1].stairs.push_back(downFlightOf(stair));
        }
    }
    for (Floor& floor : out.floors) {
        std::erase_if(floor.stairs, [](const Stair& stair) { return stair.down; });
        for (Stair& stair : floor.stairs) stair.toFloor.reset();
    }
    return out;
}

namespace {

// A closed ring as a Clipper path with a positive orientation.
Clipper2Lib::PathD ringPath(const std::vector<Vec2>& ring, bool positive)
{
    Clipper2Lib::PathD path;
    for (const Vec2& p : ring) path.emplace_back(p.x, p.y);
    if (positive == (signedArea(ring) < 0.0)) std::reverse(path.begin(), path.end());
    return path;
}

// The plan area of the footprint as paths: outlines positive, holes negative.
Clipper2Lib::PathsD areaPaths(const std::vector<PlanArea>& areas)
{
    Clipper2Lib::PathsD out;
    for (const PlanArea& area : areas) {
        out.push_back(ringPath(area.outline, true));
        for (const auto& hole : area.holes) out.push_back(ringPath(hole, false));
    }
    return out;
}

// The size of the part of a polygon that lies inside the given paths, square metres.
double overlapSize(const std::vector<Vec2>& polygon, const Clipper2Lib::PathsD& clip)
{
    if (polygon.size() < 3 || clip.empty()) return 0.0;
    const Clipper2Lib::PathsD subject{ringPath(polygon, true)};
    const Clipper2Lib::PathsD common = Clipper2Lib::Intersect(subject, clip, Clipper2Lib::FillRule::NonZero, kClipperPrecision);
    return std::fabs(Clipper2Lib::Area(common));
}

// The size of the part of a polygon that lies outside the given paths, square metres.
double outsideSize(const std::vector<Vec2>& polygon, const Clipper2Lib::PathsD& clip)
{
    if (polygon.size() < 3) return 0.0;
    const Clipper2Lib::PathsD subject{ringPath(polygon, true)};
    const Clipper2Lib::PathsD rest = Clipper2Lib::Difference(subject, clip, Clipper2Lib::FillRule::NonZero, kClipperPrecision);
    return std::fabs(Clipper2Lib::Area(rest));
}

// Says whether a position is in a room of the floor.
bool inAnyRoom(const Floor& floor, Vec2 position)
{
    for (const Room& room : floor.rooms) {
        const RoomShape shape = roomShape(floor, room);
        if (!shape.closed) continue;
        int count = 0;
        for (const std::vector<Vec2>& ring : shape.floorArea) {
            if (ring.size() >= 3 && insidePolygon(position, ring)) ++count;
        }
        if (count % 2 == 1) return true;
    }
    return false;
}

// Says whether a position is inside plan areas: in an outline and in none of its holes.
bool insideAreas(Vec2 position, const std::vector<PlanArea>& areas)
{
    for (const PlanArea& area : areas) {
        if (area.outline.size() < 3 || !insidePolygon(position, area.outline)) continue;
        const bool inHole = std::any_of(area.holes.begin(), area.holes.end(), [&](const std::vector<Vec2>& hole) {
            return hole.size() >= 3 && insidePolygon(position, hole);
        });
        if (!inHole) return true;
    }
    return false;
}

// Adds a stair_overlaps_wall problem for every wall of a floor that the footprint overlaps.
void addWallOverlaps(const Stair& stair, const std::vector<Vec2>& footprint, const Floor& floor, std::vector<StairProblem>& out)
{
    for (const Wall& wall : floor.walls) {
        Clipper2Lib::PathsD band;
        for (const auto& ring : wallBand(floor, wall)) band.push_back(ringPath(ring, true));
        if (overlapSize(footprint, band) <= kOverlapTolerance) continue;
        out.push_back({stair.id, "stair_overlaps_wall", false,
                       stairLabel(stair) + " overlaps wall " + wall.id + " on " + floor.name + ".", wall.id});
    }
}

// The distance from a point to a polygon's area: 0 inside it.
double distanceToArea(Vec2 point, const std::vector<Vec2>& polygon)
{
    if (polygon.size() < 3) return std::numeric_limits<double>::infinity();
    if (insidePolygon(point, polygon)) return 0.0;
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        best = std::min(best, projectOntoSegment(point, polygon[i], polygon[(i + 1) % polygon.size()]).distance);
    }
    return best;
}

// A height in metres with two decimals, for messages.
std::string heightText(double metres)
{
    char text[32];
    std::snprintf(text, sizeof text, "%.2f m", metres);
    return text;
}

// Something outside steps may climb to: a deck top or a door sill near their arrival point.
struct StepTarget {
    std::string what; // for the message, for example "the top of deck dk1"
    double height = 0.0;
    double distance = 0.0;
};

// The decks and doors of the floor whose area the arrival point lies in or within kStepTargetReach of.
std::vector<StepTarget> stepTargets(const Floor& floor, Vec2 arrival)
{
    std::vector<StepTarget> out;
    for (const Deck& deck : floor.decks) {
        std::vector<Vec2> outline;
        for (const PlanXY& p : deck.outline) outline.push_back({p.x, p.y});
        const double d = distanceToArea(arrival, outline);
        if (d <= kStepTargetReach) out.push_back({"the top of deck " + deck.id, deck.top, d});
    }
    for (const Opening& opening : floor.openings) {
        if (opening.type != OpeningType::Door) continue;
        const OpeningPlacement placement = openingPlacement(floor, opening);
        if (!placement.valid) continue;
        const double d = distanceToArea(arrival, placement.footprint);
        if (d <= kStepTargetReach) out.push_back({"the sill of door " + opening.id, opening.sill, d});
    }
    return out;
}

// The problems of outside steps: walls in the way, steps that stand off the ground, and a top that misses what
// the steps lead to.
void addOutsideStepProblems(const Plan& plan, const Floor& floor, const Stair& stair, const StairLayout& layout,
                            std::vector<StairProblem>& out)
{
    addWallOverlaps(stair, layout.footprint, floor, out);
    if (groundLevelFloor(plan).id != floor.id &&
        outsideSize(layout.footprint, areaPaths(floorFootprint(floor))) > kOverlapTolerance) {
        out.push_back({stair.id, "stair_off_ground", false,
                       stairLabel(stair) + " stands outside the walls of " + floor.name +
                           ", which is not at ground level, so it does not reach the ground.",
                       {}});
    }
    std::vector<StepTarget> targets = stepTargets(floor, layout.arrival);
    if (targets.empty()) return;
    for (const StepTarget& target : targets) {
        if (std::fabs(target.height - layout.rise) <= kStepRiseTolerance) return;
    }
    const auto nearest = std::min_element(targets.begin(), targets.end(),
                                          [](const StepTarget& a, const StepTarget& b) { return a.distance < b.distance; });
    out.push_back({stair.id, "stair_rise_mismatch", false,
                   stairLabel(stair) + " climbs to " + heightText(layout.rise) + ", but " + nearest->what + " is at " +
                       heightText(nearest->height) + ".",
                   {}});
}

// A length in metres with one decimal, for messages.
std::string lengthText(double metres)
{
    char text[32];
    std::snprintf(text, sizeof text, "%.1f m", metres);
    return text;
}

// The problems of a ramp: too steep to build, or longer than a ramp should be. True when it cannot be built.
bool addRampProblems(const Stair& stair, const StairLayout& layout, std::vector<StairProblem>& out)
{
    if (!isRampLayout(layout)) return false;
    const std::optional<double> slope = rampSlope(layout);
    if (!slope || *slope > kMaxRampSlope + 1e-9) {
        out.push_back({stair.id, "ramp_too_steep", true,
                       stairLabel(stair) + " is a ramp steeper than 15 percent, so it is not built.", {}});
        return true;
    }
    if (layout.length > kMaxRampLength + 1e-9) {
        out.push_back({stair.id, "ramp_too_long", false,
                       stairLabel(stair) + " is a ramp " + lengthText(layout.length) + " long, more than the " +
                           lengthText(kMaxRampLength) + " a ramp should be. Lower its rise.",
                       {}});
    }
    return false;
}

// The warning for an asset stair that has to stretch more than it may.
void addAssetStretchProblem(const Stair& stair, const StairLayout& layout, std::vector<StairProblem>& out)
{
    if (!stair.asset) return;
    const double stretch = stairAssetStretch(stair, layout.rise);
    if (stretch <= kMaxStairAssetStretch + 1e-9) return;
    const double reach = stair.asset->top * stairAssetScaleZ(stair, layout.rise);
    const double miss = std::fabs(layout.rise - reach);
    char percent[16];
    std::snprintf(percent, sizeof percent, "%.0f", stretch * 100.0);
    const std::string where = stair.rise ? "the height it climbs" : "the floor above";
    out.push_back({stair.id, "stair_asset_stretched", false,
                   stairLabel(stair) + " would need to stretch " + percent + " percent to climb " + heightText(layout.rise) +
                       ", more than the " + std::to_string(static_cast<int>(kMaxStairAssetStretch * 100.0 + 0.5)) +
                       " percent allowed, so its top step " + (reach < layout.rise ? "stops " : "rises ") + heightText(miss) +
                       (reach < layout.rise ? " short of " : " past ") + where + ".",
                   {}});
}

// Says whether a floor lies below the ground level floor.
bool belowGround(const Plan& plan, const Floor& floor)
{
    const auto here = floorIndex(plan, floor.id);
    const auto ground = floorIndex(plan, groundLevelFloor(plan).id);
    return here && ground && *here < *ground;
}

}

namespace {

// The problems of the stairs a floor holds, in stair order.
std::vector<StairProblem> ownStairProblems(const Plan& plan, const Floor& floor)
{
    std::vector<StairProblem> out;
    const Floor* above = floorAbove(plan, floor.id);
    // Stairs that climb from below ground to the ground floor may stand outside, in the cut of the ground.
    const bool toGround = above && belowGround(plan, floor) && groundLevelFloor(plan).id == above->id;
    for (const Stair& stair : floor.stairs) {
        if (!above && !stair.rise) {
            out.push_back({stair.id, "stair_no_floor_above", true, stairLabel(stair) + " has no floor above it.", {}});
            continue;
        }
        if (!findStairType(stair.type)) {
            out.push_back({stair.id, "stair_type_unknown", true,
                           "The stair type \"" + stair.type + "\" is not known. Known types: " + knownTypeIds() + ".", {}});
            continue;
        }
        const StairLayout layout = stairLayout(plan, floor, stair);
        if (!layout.status.ok() || layout.footprint.empty()) continue;
        if (addRampProblems(stair, layout, out)) continue;
        addAssetStretchProblem(stair, layout, out);
        if (stair.rise) {
            addOutsideStepProblems(plan, floor, stair, layout, out);
            continue;
        }

        if (!toGround && outsideSize(layout.footprint, areaPaths(floorFootprint(floor))) > kOverlapTolerance) {
            out.push_back({stair.id, "stair_outside_floor", false,
                           stairLabel(stair) + " reaches outside the walls and rooms of " + floor.name + ".", {}});
        }
        addWallOverlaps(stair, layout.footprint, floor, out);
        addWallOverlaps(stair, layout.footprint, *above, out);
        const bool onGround = toGround && !insideAreas(layout.arrival, floorFootprint(*above));
        if (!onGround && !inAnyRoom(*above, layout.arrival)) {
            out.push_back({stair.id, "stair_arrival_outside_room", false,
                           stairLabel(stair) + " arrives outside every room of " + above->name + ".", {}});
        }
    }
    return out;
}

// Says whether two outlines are the same ring of points, within a millimetre.
bool sameOutline(const std::vector<Vec2>& a, const std::vector<Vec2>& b)
{
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (distance(a[i], b[i]) > 1e-3) return false;
    }
    return true;
}

}

// The problems of the toFloor stairs of a floor.
std::vector<StairProblem> stairLineUpProblems(const Plan& plan, const Floor& floor)
{
    std::vector<StairProblem> out;
    const std::optional<std::size_t> from = floorIndex(plan, floor.id);
    if (!from) return out;
    for (const Stair& stair : floor.stairs) {
        if (!stair.toFloor || stair.rise) continue;
        const std::optional<std::size_t> to = floorIndex(plan, *stair.toFloor);
        if (!to) {
            out.push_back({stair.id, "stair_to_floor_unknown", false,
                           stairLabel(stair) + " is meant to reach floor " + *stair.toFloor +
                               ", which is not a floor of the plan, so it serves only the next floor.",
                           {}});
            continue;
        }
        if (*to <= *from) {
            out.push_back({stair.id, "stair_to_floor_not_above", false,
                           stairLabel(stair) + " is meant to reach " + plan.floors[*to].name + ", which is not above " +
                               floor.name + ", so it serves only the next floor.",
                           {}});
            continue;
        }
        const StairLayout base = stairLayout(plan, floor, flightOf(stair));
        if (!base.status.ok()) continue;
        std::vector<Vec2> hole = base.footprint;
        for (std::size_t k = *from + 1; k <= *to; ++k) {
            const Floor& here = plan.floors[k];
            std::vector<Vec2> footprint = hole;
            if (k < *to) {
                const StairLayout flight = stairLayout(plan, here, flightOf(stair));
                if (!flight.status.ok()) break;
                if (flight.riserCount != base.riserCount || !sameOutline(flight.footprint, base.footprint)) {
                    std::string why = flight.riserCount != base.riserCount
                                          ? "its flight there has " + std::to_string(flight.riserCount) + " risers against " +
                                                std::to_string(base.riserCount) + " on " + floor.name +
                                                ", because the floors are not the same height."
                                          : "its flight there does not cover the same area as on " + floor.name + ".";
                    out.push_back({stair.id, "stair_not_lined_up", false,
                                   stairLabel(stair) + " is not lined up on " + here.name + ": " + why, {}});
                }
                footprint = flight.footprint;
            }
            const Clipper2Lib::PathsD ours{ringPath(footprint, true)};
            for (const Stair& other : here.stairs) {
                if (other.rise) continue;
                const StairLayout theirs = stairLayout(plan, here, other);
                if (!theirs.status.ok() || overlapSize(theirs.footprint, ours) <= kOverlapTolerance) continue;
                out.push_back({stair.id, "stair_overlaps_stair", false,
                               stairLabel(stair) + " overlaps stair " + other.id + " on " + here.name + ".", {}});
            }
            hole = footprint;
        }
    }
    return out;
}

// The problems of the stairs marked down on a floor: one with no floor below it is not built.
std::vector<StairProblem> stairDownProblems(const Plan& plan, const Floor& floor)
{
    std::vector<StairProblem> out;
    for (const Stair& stair : floor.stairs) {
        if (stair.down && !stairDownTarget(plan, floor, stair)) {
            out.push_back({stair.id, "stair_down_no_floor", true, stairLabel(stair) + " goes down but has no floor below it.", {}});
        }
    }
    return out;
}

// The problems of the stairs on a floor, in stair order. A floor's extra flights count as its stairs.
std::vector<StairProblem> stairProblems(const Plan& plan, const Floor& floor)
{
    std::vector<StairProblem> out;
    if (hasStairFlights(plan)) {
        const Plan flat = withStairFlights(plan);
        const Floor* flatFloor = findFloor(flat, floor.id);
        out = flatFloor ? ownStairProblems(flat, *flatFloor) : ownStairProblems(plan, floor);
    } else {
        out = ownStairProblems(plan, floor);
    }
    for (StairProblem& problem : stairLineUpProblems(plan, floor)) out.push_back(std::move(problem));
    for (StairProblem& problem : stairDownProblems(plan, floor)) out.push_back(std::move(problem));
    return out;
}

}

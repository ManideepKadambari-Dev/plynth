#include "plynth/core/PlanObjects.h"

#include "plynth/core/DisplayNames.h"
#include "plynth/core/FinishSettings.h"
#include "plynth/core/Items.h"
#include "plynth/core/Openings.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <iterator>
#include <utility>

namespace plynth {

namespace {

constexpr std::array<std::pair<ObjectKind, std::string_view>, 24> kKindNames = {{
    {ObjectKind::Point, "point"},
    {ObjectKind::Wall, "wall"},
    {ObjectKind::Room, "room"},
    {ObjectKind::Opening, "opening"},
    {ObjectKind::Item, "item"},
    {ObjectKind::Stair, "stair"},
    {ObjectKind::Light, "light"},
    {ObjectKind::LightStrip, "light_strip"},
    {ObjectKind::Canopy, "canopy"},
    {ObjectKind::Deck, "deck"},
    {ObjectKind::Railing, "railing"},
    {ObjectKind::Dormer, "dormer"},
    {ObjectKind::Site, "site"},
    {ObjectKind::Cladding, "cladding"},
    {ObjectKind::SlatScreen, "slat_screen"},
    {ObjectKind::Column, "column"},
    {ObjectKind::Pergola, "pergola"},
    {ObjectKind::Awning, "awning"},
    {ObjectKind::Band, "band"},
    {ObjectKind::LightWell, "light_well"},
    {ObjectKind::BayWindow, "bay_window"},
    {ObjectKind::FloorVoid, "floor_void"},
    {ObjectKind::FixtureSet, "fixture_set"},
    {ObjectKind::Shell, "shell"},
}};

// How far outside the rectangle a position may be and still count as inside, so edges and rounding do not matter.
constexpr double kRectTolerance = 1e-9;

// One object of a floor with the places that say where it is on the plan.
struct Entry {
    ObjectRef ref;
    std::vector<Vec2> places;
    bool placed = false; // false for an object with no place of its own, which a rectangle never picks
};

// The outline or line of a list of plan positions.
std::vector<Vec2> toVec2(const std::vector<PlanXY>& points)
{
    std::vector<Vec2> out;
    out.reserve(points.size());
    for (const PlanXY& p : points) out.push_back({p.x, p.y});
    return out;
}

// The centre line of a wall with its curve, empty when a point is missing.
std::vector<Vec2> wallLine(const Floor& floor, const Wall& wall)
{
    const WallCurve curve = wallCurve(floor, wall);
    if (!curve.valid) return {};
    return curvePoints(curve, 0.0, curve.length);
}

// The part of a wall's centre line between two distances along it, kept inside the wall. Empty when the wall is
// not on the floor.
std::vector<Vec2> wallSpanLine(const Floor& floor, std::string_view wallId, double from, double to)
{
    const Wall* wall = findWall(floor, wallId);
    if (!wall) return {};
    const WallCurve curve = wallCurve(floor, *wall);
    if (!curve.valid) return {};
    double a = std::clamp(std::min(from, to), 0.0, curve.length);
    double b = std::clamp(std::max(from, to), 0.0, curve.length);
    return curvePoints(curve, a, b);
}

// The positions an item covers on the plan: its turned footprint, or its tilted outline.
std::vector<Vec2> itemPlaces(const Item& item)
{
    std::vector<Vec2> tilted = itemTiltedOutline(item);
    if (!tilted.empty()) return tilted;
    const ItemFootprint footprint = itemFootprint(item);
    return std::vector<Vec2>(footprint.corners.begin(), footprint.corners.end());
}

// Adds the places of one more list to another.
void append(std::vector<Vec2>& to, const std::vector<Vec2>& more)
{
    to.insert(to.end(), more.begin(), more.end());
}

// Every object of a floor in the order of the contract: by kind, each in list order.
std::vector<Entry> floorEntries(const Floor& floor)
{
    std::vector<Entry> out;
    const auto add = [&](ObjectKind kind, const Id& id, std::vector<Vec2> places) {
        Entry entry;
        entry.ref = {kind, id, floor.id};
        entry.placed = !places.empty();
        entry.places = std::move(places);
        out.push_back(std::move(entry));
    };
    for (const Point& p : floor.points) add(ObjectKind::Point, p.id, {positionOf(p)});
    for (const Wall& w : floor.walls) add(ObjectKind::Wall, w.id, wallLine(floor, w));
    for (const Room& r : floor.rooms) {
        std::vector<Vec2> places;
        for (const Id& wallId : r.walls) {
            if (const Wall* w = findWall(floor, wallId)) append(places, wallLine(floor, *w));
        }
        add(ObjectKind::Room, r.id, std::move(places));
    }
    for (const Opening& o : floor.openings) {
        const OpeningPlacement placement = openingPlacement(floor, o);
        add(ObjectKind::Opening, o.id, placement.valid ? placement.centreLine : std::vector<Vec2>{});
    }
    for (const Item& i : floor.items) add(ObjectKind::Item, i.id, itemPlaces(i));
    for (const Stair& s : floor.stairs) add(ObjectKind::Stair, s.id, {{s.x, s.y}});
    for (const LightMarker& l : floor.lights) add(ObjectKind::Light, l.id, {{l.x, l.y}});
    for (const LightStrip& s : floor.lightStrips) {
        std::vector<Vec2> places = toVec2(s.points);
        if (places.empty() && s.stair) {
            if (const Stair* stair = findStair(floor, *s.stair)) places.push_back({stair->x, stair->y});
        }
        add(ObjectKind::LightStrip, s.id, std::move(places));
    }
    for (const Canopy& c : floor.canopies) add(ObjectKind::Canopy, c.id, toVec2(c.outline));
    for (const Deck& d : floor.decks) add(ObjectKind::Deck, d.id, toVec2(d.outline));
    for (const Railing& r : floor.railings) add(ObjectKind::Railing, r.id, toVec2(r.points));
    for (const Dormer& d : floor.dormers) add(ObjectKind::Dormer, d.id, {{d.x, d.y}});
    for (const Wall& w : floor.walls) {
        for (const CladdingZone& z : w.cladding) add(ObjectKind::Cladding, z.id, wallSpanLine(floor, w.id, z.start, z.end));
    }
    for (const SlatScreen& s : floor.slatScreens) {
        const Wall* wall = findWall(floor, s.wall);
        const double length = wall ? wallLength(floor, *wall) : 0.0;
        add(ObjectKind::SlatScreen, s.id, wallSpanLine(floor, s.wall, s.start.value_or(0.0), s.end.value_or(length)));
    }
    for (const Column& c : floor.columns) add(ObjectKind::Column, c.id, {{c.x, c.y}});
    for (const Pergola& p : floor.pergolas) add(ObjectKind::Pergola, p.id, toVec2(p.outline));
    for (const Awning& a : floor.awnings) {
        const Wall* wall = findWall(floor, a.wall);
        const double length = wall ? wallLength(floor, *wall) : 0.0;
        add(ObjectKind::Awning, a.id, wallSpanLine(floor, a.wall, a.start.value_or(0.0), a.end.value_or(length)));
    }
    for (const FacadeBand& b : floor.bands) {
        std::vector<Vec2> places;
        for (const Id& wallId : b.walls) {
            if (const Wall* w = findWall(floor, wallId)) append(places, wallLine(floor, *w));
        }
        add(ObjectKind::Band, b.id, std::move(places));
    }
    for (const LightWell& w : floor.lightWells) add(ObjectKind::LightWell, w.id, toVec2(w.outline));
    for (const BayWindow& b : floor.bayWindows) {
        add(ObjectKind::BayWindow, b.id, wallSpanLine(floor, b.wall, b.offset - b.width / 2.0, b.offset + b.width / 2.0));
    }
    for (const FloorVoid& v : floor.voids) add(ObjectKind::FloorVoid, v.id, toVec2(v.outline));
    for (const FixtureSet& f : floor.fixtures) {
        std::vector<Vec2> places;
        if (f.at) {
            places.push_back({f.at->x, f.at->y});
        } else if (const Room* room = findRoom(floor, f.room)) {
            const RoomShape shape = roomShape(floor, *room);
            if (shape.closed) places.push_back(shape.labelPoint);
        }
        add(ObjectKind::FixtureSet, f.id, std::move(places));
    }
    for (const Shell& s : floor.shells) add(ObjectKind::Shell, s.id, toVec2(s.outline));
    return out;
}

// The site objects, listed after every floor object.
std::vector<Entry> siteEntries(const Plan& plan, const Floor& ground)
{
    std::vector<Entry> out;
    for (const SiteBoundary& b : plan.site.boundaries) {
        Entry entry;
        entry.ref = {ObjectKind::Site, b.id, ground.id};
        entry.places = toVec2(b.points);
        entry.placed = !entry.places.empty();
        out.push_back(std::move(entry));
    }
    for (const SiteSurface& s : plan.site.surfaces) {
        Entry entry;
        entry.ref = {ObjectKind::Site, s.id, ground.id};
        entry.places = toVec2(s.outline);
        entry.placed = !entry.places.empty();
        out.push_back(std::move(entry));
    }
    return out;
}

// Says whether a position is inside the rectangle, edges included.
bool inside(Vec2 p, Vec2 low, Vec2 high)
{
    return p.x >= low.x - kRectTolerance && p.x <= high.x + kRectTolerance && p.y >= low.y - kRectTolerance &&
           p.y <= high.y + kRectTolerance;
}

// Drops a point that a wall of the list uses.
std::vector<ObjectRef> withoutUsedPoints(const Floor& floor, const std::vector<ObjectRef>& picked)
{
    std::vector<Id> used;
    for (const ObjectRef& ref : picked) {
        if (ref.kind != ObjectKind::Wall) continue;
        if (const Wall* wall = findWall(floor, ref.id)) {
            used.push_back(wall->from);
            used.push_back(wall->to);
        }
    }
    std::vector<ObjectRef> out;
    for (const ObjectRef& ref : picked) {
        if (ref.kind == ObjectKind::Point && std::find(used.begin(), used.end(), ref.id) != used.end()) continue;
        out.push_back(ref);
    }
    return out;
}

// The picked objects of one floor, with the point rule applied.
std::vector<ObjectRef> collect(const Plan& plan, const Floor& floor, const std::function<bool(const Entry&)>& pick)
{
    std::vector<Entry> entries = floorEntries(floor);
    if (!plan.floors.empty() && groundLevelFloor(plan).id == floor.id) {
        std::vector<Entry> site = siteEntries(plan, floor);
        entries.insert(entries.end(), std::make_move_iterator(site.begin()), std::make_move_iterator(site.end()));
    }
    std::vector<ObjectRef> picked;
    for (const Entry& entry : entries) {
        if (pick(entry)) picked.push_back(entry.ref);
    }
    return withoutUsedPoints(floor, picked);
}

// The plain word for an opening.
std::string openingLabel(const Opening& opening)
{
    switch (opening.type) {
    case OpeningType::Door: return "Door";
    case OpeningType::Window: return "Window";
    case OpeningType::Plain: return "Opening";
    }
    return "Opening";
}

// The plain word for a light marker.
std::string lightLabel(const LightMarker& light)
{
    switch (light.kind) {
    case LightKind::Ceiling: return "Ceiling light";
    case LightKind::Wall: return "Wall light";
    case LightKind::Standing: return "Standing lamp";
    }
    return "Light";
}

// The plain word for a light strip.
std::string stripLabel(const LightStrip& strip)
{
    switch (strip.kind) {
    case LightStripKind::Cove: return "Cove strip";
    case LightStripKind::Soffit: return "Soffit strip";
    case LightStripKind::Edge: return "Edge strip";
    case LightStripKind::Step: return "Step strip";
    }
    return "Light strip";
}

// The plain word for a site object found by its id.
std::string siteLabel(const Plan& plan, std::string_view id)
{
    if (const SiteBoundary* b = findBoundary(plan, id)) return b->kind == BoundaryKind::Wall ? "Boundary wall" : "Fence";
    if (findGate(plan, id)) return "Gate";
    if (const SiteSurface* s = findSiteSurface(plan, id)) {
        switch (s->kind) {
        case SiteSurfaceKind::Path: return "Path";
        case SiteSurfaceKind::Driveway: return "Driveway";
        case SiteSurfaceKind::Paving: return "Paving";
        case SiteSurfaceKind::Lawn: return "Lawn";
        }
    }
    return {};
}

}

// The name of a kind in the CLI and in clips.
std::string_view objectKindName(ObjectKind kind)
{
    for (const auto& [k, name] : kKindNames) {
        if (k == kind) return name;
    }
    return "wall";
}

// The kind with this name, or empty.
std::optional<ObjectKind> objectKindFromName(std::string_view name)
{
    for (const auto& [k, n] : kKindNames) {
        if (n == name) return k;
    }
    return std::nullopt;
}

// Finds the plan object with this id and the floor that holds it.
std::optional<ObjectRef> findObject(const Plan& plan, std::string_view id)
{
    if (id.empty()) return std::nullopt;
    for (const Floor& floor : plan.floors) {
        const auto found = [&](ObjectKind kind) { return std::optional<ObjectRef>(ObjectRef{kind, Id(id), floor.id}); };
        if (findPoint(floor, id)) return found(ObjectKind::Point);
        if (findWall(floor, id)) return found(ObjectKind::Wall);
        if (findRoom(floor, id)) return found(ObjectKind::Room);
        if (findOpening(floor, id)) return found(ObjectKind::Opening);
        if (findItem(floor, id)) return found(ObjectKind::Item);
        if (findStair(floor, id)) return found(ObjectKind::Stair);
        if (findLight(floor, id)) return found(ObjectKind::Light);
        if (findLightStrip(floor, id)) return found(ObjectKind::LightStrip);
        if (findCanopy(floor, id)) return found(ObjectKind::Canopy);
        if (findDeck(floor, id)) return found(ObjectKind::Deck);
        if (findRailing(floor, id)) return found(ObjectKind::Railing);
        if (findDormer(floor, id)) return found(ObjectKind::Dormer);
        if (findCladding(floor, id)) return found(ObjectKind::Cladding);
        if (findSlatScreen(floor, id)) return found(ObjectKind::SlatScreen);
        if (findColumn(floor, id)) return found(ObjectKind::Column);
        if (findPergola(floor, id)) return found(ObjectKind::Pergola);
        if (findAwning(floor, id)) return found(ObjectKind::Awning);
        if (findBand(floor, id)) return found(ObjectKind::Band);
        if (findLightWell(floor, id)) return found(ObjectKind::LightWell);
        if (findBayWindow(floor, id)) return found(ObjectKind::BayWindow);
        if (findFloorVoid(floor, id)) return found(ObjectKind::FloorVoid);
        if (findFixtureSet(floor, id)) return found(ObjectKind::FixtureSet);
        if (findShell(floor, id)) return found(ObjectKind::Shell);
    }
    if (plan.floors.empty()) return std::nullopt;
    if (findBoundary(plan, id) || findGate(plan, id) || findSiteSurface(plan, id)) {
        return ObjectRef{ObjectKind::Site, Id(id), groundLevelFloor(plan).id};
    }
    return std::nullopt;
}

// Lists the objects of a floor that lie wholly inside a rectangle.
std::vector<ObjectRef> objectsInRect(const Plan& plan, std::string_view floorId, PlanRect rect)
{
    const Floor* floor = findFloor(plan, floorId);
    if (!floor) return {};
    const Vec2 low{std::min(rect.a.x, rect.b.x), std::min(rect.a.y, rect.b.y)};
    const Vec2 high{std::max(rect.a.x, rect.b.x), std::max(rect.a.y, rect.b.y)};
    return collect(plan, *floor, [&](const Entry& entry) {
        if (!entry.placed) return false;
        for (const Vec2& p : entry.places) {
            if (!inside(p, low, high)) return false;
        }
        return true;
    });
}

// Lists every object of a floor.
std::vector<ObjectRef> objectsOnFloor(const Plan& plan, std::string_view floorId)
{
    const Floor* floor = findFloor(plan, floorId);
    if (!floor) return {};
    return collect(plan, *floor, [](const Entry&) { return true; });
}

// The short plain name of an object.
std::string objectLabel(const Plan& plan, const ObjectRef& object)
{
    if (object.kind == ObjectKind::Site) return siteLabel(plan, object.id);
    const Floor* floor = findFloor(plan, object.floor);
    if (!floor) return {};
    const std::string_view id = object.id;
    switch (object.kind) {
    case ObjectKind::Point: return findPoint(*floor, id) ? "Corner" : "";
    case ObjectKind::Wall: return findWall(*floor, id) ? "Wall" : "";
    case ObjectKind::Room: {
        const Room* room = findRoom(*floor, id);
        return room ? roomDisplayName(*floor, *room) : std::string();
    }
    case ObjectKind::Opening: {
        const Opening* opening = findOpening(*floor, id);
        return opening ? openingLabel(*opening) : std::string();
    }
    case ObjectKind::Item: {
        const Item* item = findItem(*floor, id);
        if (!item) return {};
        if (item->generator) return wordsFromId(item->generator->name);
        return wordsFromId(item->asset);
    }
    case ObjectKind::Stair: return findStair(*floor, id) ? "Stair" : "";
    case ObjectKind::Light: {
        const LightMarker* light = findLight(*floor, id);
        return light ? lightLabel(*light) : std::string();
    }
    case ObjectKind::LightStrip: {
        const LightStrip* strip = findLightStrip(*floor, id);
        return strip ? stripLabel(*strip) : std::string();
    }
    case ObjectKind::Canopy: return findCanopy(*floor, id) ? "Canopy" : "";
    case ObjectKind::Deck: return findDeck(*floor, id) ? "Deck" : "";
    case ObjectKind::Railing: return findRailing(*floor, id) ? "Railing" : "";
    case ObjectKind::Dormer: return findDormer(*floor, id) ? "Dormer" : "";
    case ObjectKind::Cladding: return findCladding(*floor, id) ? "Cladding" : "";
    case ObjectKind::SlatScreen: return findSlatScreen(*floor, id) ? "Slat screen" : "";
    case ObjectKind::Column: return findColumn(*floor, id) ? "Column" : "";
    case ObjectKind::Pergola: return findPergola(*floor, id) ? "Pergola" : "";
    case ObjectKind::Awning: return findAwning(*floor, id) ? "Awning" : "";
    case ObjectKind::Band: {
        const FacadeBand* band = findBand(*floor, id);
        if (!band) return {};
        return band->kind == BandKind::Cornice ? "Cornice" : "Band";
    }
    case ObjectKind::LightWell: return findLightWell(*floor, id) ? "Light well" : "";
    case ObjectKind::BayWindow: return findBayWindow(*floor, id) ? "Bay window" : "";
    case ObjectKind::FloorVoid: return findFloorVoid(*floor, id) ? "Floor void" : "";
    case ObjectKind::FixtureSet: return findFixtureSet(*floor, id) ? "Ceiling fixtures" : "";
    case ObjectKind::Shell: return findShell(*floor, id) ? "Shell" : "";
    case ObjectKind::Site: break;
    }
    return {};
}

}

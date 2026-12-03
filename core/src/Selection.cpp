#include "plynth/core/Selection.h"

#include "plynth/core/Rooms.h"
#include "plynth/core/SurfaceUvs.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace plynth {

namespace {

struct CompassName {
    Compass side;
    const char* name;
    double centre;
    double half;
};

constexpr CompassName kCompass[] = {
    {Compass::North, "north", 0.0, 45.0},          {Compass::NorthEast, "north_east", 45.0, 22.5},
    {Compass::East, "east", 90.0, 45.0},           {Compass::SouthEast, "south_east", 135.0, 22.5},
    {Compass::South, "south", 180.0, 45.0},        {Compass::SouthWest, "south_west", 225.0, 22.5},
    {Compass::West, "west", 270.0, 45.0},          {Compass::NorthWest, "north_west", 315.0, 22.5},
};

// Says whether a list holds an id.
bool listed(const std::vector<Id>& ids, const Id& id)
{
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

// Says whether the room has this wall.
bool roomHasWall(const Room& room, const Id& wall)
{
    return std::find(room.walls.begin(), room.walls.end(), wall) != room.walls.end();
}

// Whether a wall passes the side filter.
bool wallOnSide(const Floor& floor, const Wall& wall, const PartFilter& filter, double north)
{
    if (!filter.side) return true;
    const std::optional<double> bearing = wallOutwardBearing(floor, wall, north);
    return bearing && bearingOnSide(*bearing, *filter.side);
}

// The refusal for a field the kind does not take.
Status notTaken(std::string_view field, SelectKind kind)
{
    return fail(ErrorCode::InvalidValue,
                "The filter " + std::string(field) + " does not apply to " + std::string(selectKindName(kind)) + "s.");
}

}

std::string_view selectKindName(SelectKind kind)
{
    switch (kind) {
    case SelectKind::Wall: return "wall";
    case SelectKind::Opening: return "opening";
    case SelectKind::Item: return "item";
    case SelectKind::Room: return "room";
    }
    return "wall";
}

std::optional<SelectKind> selectKindFromName(std::string_view name)
{
    for (const SelectKind kind : {SelectKind::Wall, SelectKind::Opening, SelectKind::Item, SelectKind::Room}) {
        if (selectKindName(kind) == name) return kind;
    }
    return std::nullopt;
}

std::string_view compassName(Compass side)
{
    for (const CompassName& c : kCompass) {
        if (c.side == side) return c.name;
    }
    return "north";
}

std::optional<Compass> compassFromName(std::string_view name)
{
    for (const CompassName& c : kCompass) {
        if (name == c.name) return c.side;
    }
    return std::nullopt;
}

// Turns a plan direction into a compass bearing.
double compassBearing(Vec2 direction, double northDegrees)
{
    double bearing = std::atan2(direction.x, -direction.y) * 180.0 / std::numbers::pi - northDegrees;
    bearing = std::fmod(bearing, 360.0);
    if (bearing < 0.0) bearing += 360.0;
    if (bearing >= 360.0) bearing -= 360.0;
    return bearing;
}

// Says whether a bearing is inside a side's range.
bool bearingOnSide(double bearing, Compass side)
{
    for (const CompassName& c : kCompass) {
        if (c.side != side) continue;
        double diff = std::fabs(std::fmod(bearing - c.centre, 360.0));
        if (diff > 180.0) diff = 360.0 - diff;
        return diff <= c.half + 1e-6;
    }
    return false;
}

// The bearing of a wall's face that looks into no room, when only one face does not.
std::optional<double> wallOutwardBearing(const Floor& floor, const Wall& wall, double northDegrees)
{
    const WallCurve curve = wallCurve(floor, wall);
    if (!curve.valid) return std::nullopt;
    const double middle = curve.length / 2.0;
    const Vec2 at = pointAlong(curve, middle);
    const Vec2 right = rightOf(tangentAlong(curve, middle));
    const double reach = wall.thickness / 2.0 + 0.05;
    const bool rightHasRoom = !roomAt(floor, {at.x + right.x * reach, at.y + right.y * reach}).empty();
    const bool leftHasRoom = !roomAt(floor, {at.x - right.x * reach, at.y - right.y * reach}).empty();
    if (rightHasRoom == leftHasRoom) return std::nullopt;
    const Vec2 outward = rightHasRoom ? Vec2{-right.x, -right.y} : right;
    return compassBearing(outward, northDegrees);
}

// Walks the floors and lists the parts that match.
PartSelection selectParts(const Project& project, const PartFilter& filter)
{
    PartSelection out;
    const Plan& plan = project.plan;
    const double north = project.settings.lighting.sun.north;

    if (filter.floor && !findFloor(plan, *filter.floor)) {
        out.status = fail(ErrorCode::NotFound, "There is no floor " + *filter.floor + ".");
        return out;
    }
    const Floor* roomFloor = nullptr;
    const Room* room = nullptr;
    if (filter.room) {
        roomFloor = findFloorContaining(plan, *filter.room);
        room = roomFloor ? findRoom(*roomFloor, *filter.room) : nullptr;
        if (!room) {
            out.status = fail(ErrorCode::NotFound, "There is no room " + *filter.room + ".");
            return out;
        }
    }
    std::optional<OpeningType> openingType;
    switch (filter.kind) {
    case SelectKind::Wall:
        if (filter.type) { out.status = notTaken("type", filter.kind); return out; }
        if (filter.asset) { out.status = notTaken("asset", filter.kind); return out; }
        break;
    case SelectKind::Opening:
        if (filter.type) {
            openingType = openingTypeFromName(*filter.type);
            if (!openingType) {
                out.status = fail(ErrorCode::InvalidValue, "The opening type '" + *filter.type + "' is unknown. Use door, window or plain.");
                return out;
            }
        }
        break;
    case SelectKind::Item:
        if (filter.side) { out.status = notTaken("side", filter.kind); return out; }
        if (filter.type) { out.status = notTaken("type", filter.kind); return out; }
        break;
    case SelectKind::Room:
        if (filter.side) { out.status = notTaken("side", filter.kind); return out; }
        if (filter.asset) { out.status = notTaken("asset", filter.kind); return out; }
        break;
    }

    for (const Floor& floor : plan.floors) {
        if (filter.floor && floor.id != *filter.floor) continue;
        if (room && roomFloor->id != floor.id) continue;
        RoomShapeScope roomShapes(floor);
        const auto add = [&](const Id& id) {
            if (filter.ids.empty() || listed(filter.ids, id)) out.parts.push_back({id, floor.id});
        };
        switch (filter.kind) {
        case SelectKind::Wall:
            for (const Wall& wall : floor.walls) {
                if (room && !roomHasWall(*room, wall.id)) continue;
                if (!wallOnSide(floor, wall, filter, north)) continue;
                add(wall.id);
            }
            break;
        case SelectKind::Opening:
            for (const Opening& opening : floor.openings) {
                if (openingType && opening.type != *openingType) continue;
                if (filter.asset && opening.frame.value_or("") != *filter.asset) continue;
                if (room && !roomHasWall(*room, opening.wall)) continue;
                if (filter.side) {
                    const Wall* wall = findWall(floor, opening.wall);
                    if (!wall || !wallOnSide(floor, *wall, filter, north)) continue;
                }
                add(opening.id);
            }
            break;
        case SelectKind::Item:
            for (const Item& item : floor.items) {
                if (filter.asset && item.asset != *filter.asset) continue;
                if (room && item.room != room->id) continue;
                add(item.id);
            }
            break;
        case SelectKind::Room:
            for (const Room& r : floor.rooms) {
                if (room && r.id != room->id) continue;
                if (filter.type && r.type.value_or("") != *filter.type) continue;
                add(r.id);
            }
            break;
        }
    }
    for (const Id& id : filter.ids) {
        const bool found = std::any_of(out.parts.begin(), out.parts.end(), [&](const PartRef& p) { return p.id == id; });
        if (!found && !findFloorContaining(plan, id)) {
            out.status = fail(ErrorCode::NotFound, "There is no part " + id + ".");
            out.parts.clear();
            return out;
        }
    }
    return out;
}

namespace {

// Says whether a change sets a texture placement.
bool changesPlacement(const PartChange& c)
{
    return c.uvOffset || c.uvRotation || c.uvTileSize || c.uvReset;
}

}

// Says whether nothing is set.
bool changeIsEmpty(const PartChange& c)
{
    return !c.thickness && !c.height && !c.clearHeight && !c.width && !c.sill && !c.type && !c.shape && !c.asset &&
           !c.materialInside && !c.materialOutside && !c.floorMaterial && !c.wallMaterial && !c.ceilingMaterial &&
           !changesPlacement(c);
}

// Checks that every field set is one the kind takes.
Status checkPartChange(SelectKind kind, const PartChange& c)
{
    if (changeIsEmpty(c)) return fail(ErrorCode::InvalidValue, "The change sets nothing.");
    const auto refuse = [&](const char* field) {
        return fail(ErrorCode::InvalidValue,
                    "The change " + std::string(field) + " does not apply to " + std::string(selectKindName(kind)) + "s.");
    };
    const bool wall = kind == SelectKind::Wall;
    const bool opening = kind == SelectKind::Opening;
    const bool item = kind == SelectKind::Item;
    const bool room = kind == SelectKind::Room;
    if (c.thickness && !wall) return refuse("thickness");
    if (c.height && !(wall || opening)) return refuse("height");
    if (c.clearHeight && !wall) return refuse("clear height");
    if (c.clearHeight && c.height) return fail(ErrorCode::InvalidValue, "Give a height or clear the height, not both.");
    if (c.width && !opening) return refuse("width");
    if (c.sill && !opening) return refuse("sill");
    if (c.type && !(opening || room)) return refuse("type");
    if (c.shape && !opening) return refuse("shape");
    if (c.asset && !(opening || item)) return refuse("asset");
    if (c.assetSize && !item) return refuse("asset size");
    if ((c.materialInside || c.materialOutside) && !wall) return refuse("material");
    if ((c.floorMaterial || c.wallMaterial || c.ceilingMaterial) && !room) return refuse("material");
    if ((changesPlacement(c) || c.uvSurface) && !(wall || room)) return refuse("texture placement");
    if (c.uvSurface && !changesPlacement(c)) return fail(ErrorCode::InvalidValue, "A surface choice needs a texture placement change.");
    if (c.uvSurface) {
        const bool known = wall ? (*c.uvSurface == "left" || *c.uvSurface == "right") : (*c.uvSurface == "floor" || *c.uvSurface == "ceiling");
        if (!known) {
            return fail(ErrorCode::InvalidValue, std::string("The surface '") + *c.uvSurface + "' is unknown. Use " +
                                                     (wall ? "left or right" : "floor or ceiling") + ", or leave it out for both.");
        }
    }
    if (c.uvReset && (c.uvOffset || c.uvRotation || c.uvTileSize)) {
        return fail(ErrorCode::InvalidValue, "Reset the texture placement or change it, not both.");
    }
    SurfaceUv probe;
    probe.slot = "probe";
    if (c.uvOffset) {
        probe.offsetU = (*c.uvOffset)[0];
        probe.offsetV = (*c.uvOffset)[1];
    }
    if (c.uvRotation) probe.rotation = *c.uvRotation;
    if (c.uvTileSize && *c.uvTileSize != 0.0) probe.tileSize = c.uvTileSize;
    if (Status s = checkSurfaceUv(probe, ""); !s.ok()) return s;
    return {};
}

}

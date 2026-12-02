#include "plynth/core/Flats.h"

#include "plynth/core/Geometry.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/StairCores.h"
#include "plynth/core/Stairs.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace plynth {

namespace {

// Says whether two segments cross.
bool segmentsCross(Vec2 a, Vec2 b, Vec2 c, Vec2 d)
{
    const auto side = [](Vec2 p, Vec2 q, Vec2 r) { return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x); };
    const double d1 = side(a, b, c);
    const double d2 = side(a, b, d);
    const double d3 = side(c, d, a);
    const double d4 = side(c, d, b);
    return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0));
}

// Says whether two polygons overlap or come within reach of each other.
bool polygonsNear(const std::vector<Vec2>& a, const std::vector<Vec2>& b, double reach)
{
    if (a.size() < 3 || b.size() < 3) return false;
    if (insidePolygon(a.front(), b) || insidePolygon(b.front(), a)) return true;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const Vec2 a1 = a[i];
        const Vec2 a2 = a[(i + 1) % a.size()];
        for (std::size_t j = 0; j < b.size(); ++j) {
            const Vec2 b1 = b[j];
            const Vec2 b2 = b[(j + 1) % b.size()];
            if (segmentsCross(a1, a2, b1, b2)) return true;
            if (projectOntoSegment(a1, b1, b2).distance <= reach || projectOntoSegment(a2, b1, b2).distance <= reach
                || projectOntoSegment(b1, a1, a2).distance <= reach || projectOntoSegment(b2, a1, a2).distance <= reach) {
                return true;
            }
        }
    }
    return false;
}

// Says whether a room is a corridor.
bool isCorridor(const Room& room)
{
    return room.type && *room.type == kCorridorRoomType;
}

// Says whether a room lists a wall.
bool roomHasWall(const Room& room, const Id& wall)
{
    return std::find(room.walls.begin(), room.walls.end(), wall) != room.walls.end();
}

// The outer ring of every stair footprint that starts on the floor or arrives at it, and the outline of every
// stair core that runs through the floor.
std::vector<std::vector<Vec2>> stairFootprints(const Plan& plan, const Floor& floor)
{
    std::vector<std::vector<Vec2>> out;
    const auto floorAt = std::find_if(plan.floors.begin(), plan.floors.end(), [&](const Floor& f) { return f.id == floor.id; });
    const std::size_t floorIndex = static_cast<std::size_t>(floorAt - plan.floors.begin());
    for (const StairCore& core : plan.stairCores) {
        const auto range = stairCoreRange(plan, core);
        if (!range || floorIndex < range->first || floorIndex > range->second || core.outline.size() < 3) continue;
        std::vector<Vec2> ring;
        for (const PlanXY& p : core.outline) ring.push_back({p.x, p.y});
        out.push_back(std::move(ring));
    }
    for (const Stair& stair : stairsOnFloor(plan, floor)) {
        const StairLayout layout = stairLayout(plan, floor, stair);
        if (layout.status.ok() && !layout.footprint.empty()) out.push_back(layout.footprint);
    }
    for (const StairLayout& layout : stairsArrivingAt(plan, floor.id)) {
        if (!layout.footprint.empty()) out.push_back(layout.footprint);
    }
    return out;
}

// Says whether any corridor room joined to this one by an opening comes near a stair footprint or a stair core.
bool corridorReachesStair(const Plan& plan, const Floor& floor, const Room& start)
{
    const std::vector<std::vector<Vec2>> stairs = stairFootprints(plan, floor);
    if (stairs.empty()) return false;
    std::set<Id> seen{start.id};
    std::vector<const Room*> queue{&start};
    for (std::size_t at = 0; at < queue.size(); ++at) {
        const Room& room = *queue[at];
        const RoomShape shape = roomShape(floor, room);
        if (shape.closed && !shape.rings.empty()) {
            for (const auto& footprint : stairs) {
                if (polygonsNear(shape.rings.front(), footprint, kCorridorStairReach)) return true;
            }
        }
        for (const Opening& opening : floor.openings) {
            if (!roomHasWall(room, opening.wall)) continue;
            for (const Room& other : floor.rooms) {
                if (!isCorridor(other) || seen.count(other.id) || !roomHasWall(other, opening.wall)) continue;
                seen.insert(other.id);
                queue.push_back(&other);
            }
        }
    }
    return false;
}

// Makes a problem about a flat.
BuildProblem flatProblem(std::string code, std::string message, const Floor& floor, const Flat& flat)
{
    BuildProblem p;
    p.code = std::move(code);
    p.severity = BuildSeverity::Warning;
    p.message = std::move(message);
    p.floor = floor.id;
    p.object = flat.id;
    p.step = std::string(kCheckStep);
    return p;
}

}

// Trims spaces at both ends.
std::string trimmedFlatName(std::string_view name)
{
    std::size_t start = 0;
    std::size_t end = name.size();
    while (start < end && name[start] == ' ') ++start;
    while (end > start && name[end - 1] == ' ') --end;
    return std::string(name.substr(start, end - start));
}

// Checks a flat name.
Status checkFlatName(std::string_view name)
{
    const std::string text = trimmedFlatName(name);
    if (text.empty()) return fail(ErrorCode::InvalidValue, "A flat needs a name.");
    if (text.size() > kMaxFlatName) {
        return fail(ErrorCode::InvalidValue, "A flat name is at most " + std::to_string(kMaxFlatName) + " characters.");
    }
    for (const char c : text) {
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) {
            return fail(ErrorCode::InvalidValue, "A flat name cannot hold control characters.");
        }
    }
    return {};
}

// Finds the flat that holds a room.
const Flat* flatOfRoom(const Floor& floor, std::string_view roomId)
{
    for (const Flat& flat : floor.flats) {
        if (std::find(flat.rooms.begin(), flat.rooms.end(), roomId) != flat.rooms.end()) return &flat;
    }
    return nullptr;
}

// Checks the values for a flat of this floor.
Status checkFlatValues(const Floor& floor, const Flat& flat)
{
    if (auto s = checkFlatName(flat.name); !s.ok()) return s;
    std::set<Id> seen;
    for (const Id& roomId : flat.rooms) {
        if (!findRoom(floor, roomId)) return fail(ErrorCode::NotFound, "There is no room " + roomId + " on this floor.");
        if (!seen.insert(roomId).second) return fail(ErrorCode::InvalidValue, "Room " + roomId + " is listed twice.");
        const Flat* other = flatOfRoom(floor, roomId);
        if (other && other->id != flat.id) {
            return fail(ErrorCode::AlreadyExists, "Room " + roomId + " is already in flat " + other->id + " (" + other->name + ").");
        }
    }
    if (flat.frontDoor) {
        const Opening* door = findOpening(floor, *flat.frontDoor);
        if (!door) return fail(ErrorCode::NotFound, "There is no opening " + *flat.frontDoor + " on this floor.");
        if (door->type != OpeningType::Door) return fail(ErrorCode::InvalidValue, "Opening " + door->id + " is not a door.");
    }
    return {};
}

// Lists what is wrong with the flats of a floor.
std::vector<BuildProblem> flatProblems(const Plan& plan, const Floor& floor)
{
    std::vector<BuildProblem> out;
    for (const Flat& flat : floor.flats) {
        const std::string label = "Flat " + flat.name;
        std::vector<const Room*> rooms;
        for (const Id& roomId : flat.rooms) {
            if (const Room* room = findRoom(floor, roomId)) {
                rooms.push_back(room);
            } else {
                out.push_back(flatProblem("flat_room_missing", label + " lists room " + roomId + ", which is gone.", floor, flat));
            }
        }
        if (flat.rooms.empty()) out.push_back(flatProblem("flat_no_rooms", label + " has no rooms.", floor, flat));
        if (!flat.frontDoor) {
            if (!flat.rooms.empty()) out.push_back(flatProblem("flat_no_front_door", label + " has no front door.", floor, flat));
            continue;
        }
        const Opening* door = findOpening(floor, *flat.frontDoor);
        if (!door || door->type != OpeningType::Door) {
            out.push_back(flatProblem("flat_front_door_missing",
                                      label + " names " + *flat.frontDoor + " as its front door, but that door is gone.", floor, flat));
            continue;
        }
        const bool inFlat = std::any_of(rooms.begin(), rooms.end(), [&](const Room* r) { return roomHasWall(*r, door->wall); });
        if (!inFlat) {
            out.push_back(flatProblem("flat_front_door_not_in_flat",
                                      label + ": front door " + door->id + " is not on a wall of the flat's rooms.", floor, flat));
            continue;
        }
        const Room* corridor = nullptr;
        for (const Room& room : floor.rooms) {
            const bool mine = std::find(flat.rooms.begin(), flat.rooms.end(), room.id) != flat.rooms.end();
            if (!mine && isCorridor(room) && roomHasWall(room, door->wall)) {
                corridor = &room;
                break;
            }
        }
        if (!corridor) {
            out.push_back(flatProblem("flat_front_door_no_corridor",
                                      label + ": front door " + door->id + " does not open onto a corridor (a room of type hall).",
                                      floor, flat));
            continue;
        }
        if (!corridorReachesStair(plan, floor, *corridor)) {
            out.push_back(flatProblem("flat_corridor_no_stair",
                                      label + ": the corridor " + corridor->id + " does not reach a stair.", floor, flat));
        }
    }
    return out;
}

}

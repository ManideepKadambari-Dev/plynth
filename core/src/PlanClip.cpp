#include "plynth/core/PlanClip.h"

#include "plynth/core/PlanObjects.h"
#include "plynth/core/ProjectJson.h"

#include <algorithm>
#include <set>

namespace plynth {

namespace {

// Collects what a clip holds beyond the objects asked for, so the copy stands on its own.
struct Closure {
    const Floor& source;
    std::set<Id> copied;  // everything copied as a whole
    std::set<Id> anchors; // ids kept only because a copied object needs them

    bool isCopied(const Id& id) const { return copied.count(id) != 0; }
    bool isAnchor(const Id& id) const { return anchors.count(id) != 0; }

    // Keeps a wall and its two points.
    void anchorWall(const Id& wallId)
    {
        if (isCopied(wallId)) return;
        const Wall* wall = findWall(source, wallId);
        if (!wall) return;
        anchors.insert(wallId);
        for (const Id& pointId : {wall->from, wall->to}) {
            if (!isCopied(pointId) && findPoint(source, pointId)) anchors.insert(pointId);
        }
    }

    // Keeps a room with its walls and their points.
    void anchorRoom(const Id& roomId)
    {
        if (isCopied(roomId)) return;
        const Room* room = findRoom(source, roomId);
        if (!room) return;
        anchors.insert(roomId);
        for (const Id& wallId : room->walls) anchorWall(wallId);
    }

    void anchorStair(const Id& stairId)
    {
        if (!isCopied(stairId) && findStair(source, stairId)) anchors.insert(stairId);
    }

    void anchorDeck(const Id& deckId)
    {
        if (!isCopied(deckId) && findDeck(source, deckId)) anchors.insert(deckId);
    }
};

// Works out the closure of the copied ids on a floor.
void completeClosure(Closure& c)
{
    for (const Room& room : c.source.rooms) {
        if (!c.isCopied(room.id)) continue;
        for (const Id& wallId : room.walls) {
            if (findWall(c.source, wallId)) c.copied.insert(wallId);
        }
    }
    for (const Wall& wall : c.source.walls) {
        if (!c.isCopied(wall.id)) continue;
        for (const Id& pointId : {wall.from, wall.to}) {
            if (findPoint(c.source, pointId)) c.copied.insert(pointId);
        }
    }
    for (const Opening& o : c.source.openings) {
        if (c.isCopied(o.id)) c.anchorWall(o.wall);
    }
    for (const Item& i : c.source.items) {
        if (c.isCopied(i.id) && i.wall) c.anchorWall(*i.wall);
    }
    for (const SlatScreen& s : c.source.slatScreens) {
        if (c.isCopied(s.id)) c.anchorWall(s.wall);
    }
    for (const Awning& a : c.source.awnings) {
        if (c.isCopied(a.id)) c.anchorWall(a.wall);
    }
    for (const BayWindow& b : c.source.bayWindows) {
        if (c.isCopied(b.id)) c.anchorWall(b.wall);
    }
    for (const Wall& wall : c.source.walls) {
        if (c.isCopied(wall.id)) continue;
        for (const CladdingZone& zone : wall.cladding) {
            if (c.isCopied(zone.id)) c.anchorWall(wall.id);
        }
    }
    for (const LightStrip& s : c.source.lightStrips) {
        if (c.isCopied(s.id) && s.stair) c.anchorStair(*s.stair);
    }
    for (const Railing& r : c.source.railings) {
        if (c.isCopied(r.id) && r.host) c.anchorDeck(*r.host);
    }
    for (const FacadeBand& b : c.source.bands) {
        if (!c.isCopied(b.id)) continue;
        for (const Id& wallId : b.walls) c.anchorWall(wallId);
    }
    for (const FixtureSet& f : c.source.fixtures) {
        if (c.isCopied(f.id)) c.anchorRoom(f.room);
    }
}

// Copies the objects of a list that are copied whole, or, for the ids in keep, kept as anchors.
template <class T>
void pick(const std::vector<T>& from, std::vector<T>& to, const Closure& c, bool withAnchors)
{
    for (const T& object : from) {
        if (c.isCopied(object.id) || (withAnchors && c.isAnchor(object.id))) to.push_back(object);
    }
}

// Builds the floor of the clip.
Floor clipFloor(const Closure& c)
{
    const Floor& src = c.source;
    Floor out;
    out.id = src.id;
    out.name = src.name;
    out.ceilingHeight = src.ceilingHeight;
    out.slabThickness = src.slabThickness;
    out.imageOffset = src.imageOffset;
    out.stepsAtDoors = src.stepsAtDoors;
    pick(src.points, out.points, c, true);
    for (const Wall& wall : src.walls) {
        if (c.isCopied(wall.id)) {
            out.walls.push_back(wall);
        } else if (c.isAnchor(wall.id)) {
            Wall anchored = wall;
            anchored.cladding.clear();
            for (const CladdingZone& zone : wall.cladding) {
                if (c.isCopied(zone.id)) anchored.cladding.push_back(zone);
            }
            out.walls.push_back(std::move(anchored));
        }
    }
    pick(src.rooms, out.rooms, c, true);
    pick(src.openings, out.openings, c, false);
    for (const Item& item : src.items) {
        if (!c.isCopied(item.id)) continue;
        Item copy = item;
        if (copy.room && !c.isCopied(*copy.room)) copy.room.reset();
        if (copy.on && !c.isCopied(*copy.on)) copy.on.reset();
        out.items.push_back(std::move(copy));
    }
    pick(src.stairs, out.stairs, c, true);
    for (const LightMarker& light : src.lights) {
        if (!c.isCopied(light.id)) continue;
        LightMarker copy = light;
        if (copy.room && !c.isCopied(*copy.room)) copy.room.reset();
        out.lights.push_back(std::move(copy));
    }
    pick(src.decks, out.decks, c, true);
    pick(src.railings, out.railings, c, false);
    pick(src.canopies, out.canopies, c, false);
    pick(src.dormers, out.dormers, c, false);
    pick(src.lightStrips, out.lightStrips, c, false);
    pick(src.slatScreens, out.slatScreens, c, false);
    pick(src.columns, out.columns, c, false);
    pick(src.pergolas, out.pergolas, c, false);
    pick(src.awnings, out.awnings, c, false);
    pick(src.bands, out.bands, c, false);
    pick(src.lightWells, out.lightWells, c, false);
    pick(src.bayWindows, out.bayWindows, c, false);
    pick(src.voids, out.voids, c, false);
    pick(src.fixtures, out.fixtures, c, false);
    pick(src.shells, out.shells, c, false);
    return out;
}

// The ids of the anchors in the order of the clip's floor.
std::vector<Id> anchorList(const Floor& floor, const Closure& c)
{
    std::vector<Id> out;
    const auto take = [&](const auto& list) {
        for (const auto& object : list) {
            if (c.isAnchor(object.id)) out.push_back(object.id);
        }
    };
    take(floor.points);
    take(floor.walls);
    take(floor.rooms);
    take(floor.stairs);
    take(floor.decks);
    return out;
}

}

// Copies objects of one floor, and the site objects named, into a clip.
ClipBuild copyObjects(const Plan& plan, std::span<const Id> ids)
{
    ClipBuild build;
    if (ids.empty()) {
        build.status = fail(ErrorCode::InvalidValue, "Nothing is chosen to copy.");
        return build;
    }
    std::vector<ObjectRef> refs;
    for (const Id& id : ids) {
        const std::optional<ObjectRef> ref = findObject(plan, id);
        if (!ref) {
            build.status = fail(ErrorCode::NotFound, "There is no plan object with the id " + id + ".");
            return build;
        }
        refs.push_back(*ref);
    }
    Id floorId;
    for (const ObjectRef& ref : refs) {
        if (ref.kind == ObjectKind::Site) continue;
        if (floorId.empty()) floorId = ref.floor;
        if (ref.floor != floorId) {
            build.status = fail(ErrorCode::InvalidValue, "The objects are on different floors. Copy the objects of one floor at a time.");
            return build;
        }
    }
    if (floorId.empty()) floorId = groundLevelFloor(plan).id;
    const Floor* source = findFloor(plan, floorId);
    if (!source) {
        build.status = fail(ErrorCode::NotFound, "There is no floor " + floorId + ".");
        return build;
    }

    Closure closure{*source, {}, {}};
    std::set<Id> siteIds;
    for (const ObjectRef& ref : refs) {
        if (ref.kind != ObjectKind::Site) {
            closure.copied.insert(ref.id);
            continue;
        }
        const SiteBoundary* boundary = nullptr;
        if (findGate(plan, ref.id, &boundary) && boundary) {
            siteIds.insert(boundary->id);
        } else {
            siteIds.insert(ref.id);
        }
    }
    completeClosure(closure);

    PlanClip clip;
    clip.fromFloor = floorId;
    clip.plan.scale = plan.scale;
    clip.plan.roof = plan.roof;
    clip.plan.floors.push_back(clipFloor(closure));
    for (const SiteBoundary& boundary : plan.site.boundaries) {
        if (siteIds.count(boundary.id)) clip.plan.site.boundaries.push_back(boundary);
    }
    for (const SiteSurface& surface : plan.site.surfaces) {
        if (siteIds.count(surface.id)) clip.plan.site.surfaces.push_back(surface);
    }
    clip.anchors = anchorList(clip.plan.floors.front(), closure);
    if (const Status s = checkPlan(clip.plan); !s.ok()) {
        build.status = fail(ErrorCode::InvalidValue, "These objects cannot be copied: " + s.message, s.where);
        return build;
    }
    build.clip = std::move(clip);
    return build;
}

// The file form of a clip.
Json clipToJson(const PlanClip& clip)
{
    Json json = Json::object();
    json["format"] = std::string(kClipFormat);
    json["version"] = kClipVersion;
    json["from_floor"] = clip.fromFloor;
    Json anchors = Json::array();
    for (const Id& id : clip.anchors) anchors.push_back(id);
    json["anchors"] = std::move(anchors);
    json["plan"] = planToJson(clip.plan);
    return json;
}

// Reads a clip from its file form.
ClipRead clipFromJson(const Json& json)
{
    ClipRead read;
    if (!json.is_object() || !json.contains("format") || !json["format"].is_string() ||
        json["format"].get<std::string>() != kClipFormat) {
        read.status = fail(ErrorCode::BadFile, "This is not a Plynth clip.", "/format");
        return read;
    }
    if (!json.contains("version") || !json["version"].is_number_integer()) {
        read.status = fail(ErrorCode::BadFile, "The clip has no version.", "/version");
        return read;
    }
    const int version = json["version"].get<int>();
    if (version > kClipVersion) {
        read.status = fail(ErrorCode::UnsupportedVersion,
                           "This clip was made by a newer Plynth (clip version " + std::to_string(version) + "). Update Plynth to paste it.",
                           "/version");
        return read;
    }
    if (version < 1) {
        read.status = fail(ErrorCode::BadFile, "The clip version must be 1 or more.", "/version");
        return read;
    }
    for (const auto& item : json.items()) {
        const std::string& key = item.key();
        if (key != "format" && key != "version" && key != "from_floor" && key != "anchors" && key != "plan") {
            read.status = fail(ErrorCode::BadFile, "The clip has an unknown field \"" + key + "\".", "/" + key);
            return read;
        }
    }
    if (!json.contains("from_floor") || !json["from_floor"].is_string()) {
        read.status = fail(ErrorCode::BadFile, "The clip needs the floor it was copied from.", "/from_floor");
        return read;
    }
    if (!json.contains("anchors") || !json["anchors"].is_array()) {
        read.status = fail(ErrorCode::BadFile, "The clip needs a list of anchors.", "/anchors");
        return read;
    }
    if (!json.contains("plan") || !json["plan"].is_object()) {
        read.status = fail(ErrorCode::BadFile, "The clip needs its objects as a plan.", "/plan");
        return read;
    }
    PlanClip clip;
    clip.fromFloor = json["from_floor"].get<std::string>();
    for (std::size_t i = 0; i < json["anchors"].size(); ++i) {
        const Json& entry = json["anchors"][i];
        if (!entry.is_string()) {
            read.status = fail(ErrorCode::BadFile, "An anchor must be an id.", "/anchors/" + std::to_string(i));
            return read;
        }
        const Id id = entry.get<std::string>();
        if (std::find(clip.anchors.begin(), clip.anchors.end(), id) != clip.anchors.end()) {
            read.status = fail(ErrorCode::BadFile, "The anchor " + id + " is listed twice.", "/anchors/" + std::to_string(i));
            return read;
        }
        clip.anchors.push_back(id);
    }
    PlanRead plan = planFromJson(json["plan"]);
    if (!plan.status.ok()) {
        read.status = plan.status;
        read.status.where = "/plan" + plan.status.where;
        return read;
    }
    if (plan.plan.floors.size() != 1) {
        read.status = fail(ErrorCode::BadFile, "A clip holds the objects of one floor.", "/plan/floors");
        return read;
    }
    clip.plan = std::move(plan.plan);
    if (clip.plan.floors.front().id != clip.fromFloor) {
        read.status = fail(ErrorCode::BadFile, "The clip's floor is not the floor it says it came from.", "/from_floor");
        return read;
    }
    for (const Id& id : clip.anchors) {
        if (!idInUse(clip.plan, id)) {
            read.status = fail(ErrorCode::BadFile, "The anchor " + id + " is not in the clip.", "/anchors");
            return read;
        }
    }
    read.clip = std::move(clip);
    return read;
}

}

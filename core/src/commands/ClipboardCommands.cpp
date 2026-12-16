#include "plynth/core/commands/ClipboardCommands.h"

#include "MoveSupport.h"

#include "plynth/core/Rooms.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace plynth {

namespace {

// Does the work of one paste on a plan, and keeps what it made.
struct Pasting {
    Plan& plan;
    Floor& floor;
    const PlanClip& clip;
    const Floor& src;
    Vec2 offset;
    std::vector<std::pair<Id, Id>>& newIds;
    std::vector<ObjectRef>& pasted;
    std::vector<std::string>& skipped;
    std::set<Id> anchors;
    std::map<std::string, unsigned> counters;

    Pasting(Plan& p, Floor& f, const PlanClip& c, Vec2 o, std::vector<std::pair<Id, Id>>& ids, std::vector<ObjectRef>& made,
            std::vector<std::string>& left)
        : plan(p), floor(f), clip(c), src(c.plan.floors.front()), offset(o), newIds(ids), pasted(made), skipped(left),
          anchors(c.anchors.begin(), c.anchors.end())
    {
    }

    bool isAnchor(const Id& id) const { return anchors.count(id) != 0; }

    // The new id of a clip object, drawn the first time and the same afterwards.
    Id mapId(const Id& old, std::string_view prefix)
    {
        for (const auto& [from, to] : newIds) {
            if (from == old) return to;
        }
        const auto taken = [&](const Id& candidate) {
            return idInUse(plan, candidate) ||
                   std::any_of(newIds.begin(), newIds.end(), [&](const auto& pair) { return pair.second == candidate; });
        };
        Id fresh = newId(plan, prefix);
        for (int attempt = 0; attempt < 8 && taken(fresh); ++attempt) fresh = newId(plan, prefix);
        if (taken(fresh)) {
            // A source that counts gives the same id again until the object is in the plan, so count on from here.
            unsigned& next = counters[std::string(prefix)];
            if (next == 0) next = 1;
            Id candidate;
            do {
                candidate = std::string(prefix) + std::to_string(next++);
            } while (taken(candidate));
            fresh = candidate;
        }
        newIds.emplace_back(old, fresh);
        return fresh;
    }

    // The id a reference to a clip object has here: the new id of a pasted object, the same id for an anchor.
    Id mapped(const Id& old) const
    {
        for (const auto& [from, to] : newIds) {
            if (from == old) return to;
        }
        return old;
    }

    // Says that an object was left out and why.
    void skip(ObjectKind kind, const Id& id, const std::string& reason)
    {
        std::string label = objectLabel(clip.plan, ObjectRef{kind, id, src.id});
        if (label.empty()) label = std::string(objectKindName(kind));
        skipped.push_back(label + " was left out: " + reason);
    }

    // Records a pasted object.
    void made(ObjectKind kind, const Id& id) { pasted.push_back(ObjectRef{kind, id, floor.id}); }

    // Says whether a wall the pasted object needs is there: the pasted copy of a wall, or the anchor on this floor.
    bool wallHere(const Id& clipWall) const { return isAnchor(clipWall) ? findWall(floor, clipWall) != nullptr : true; }

    static constexpr const char* kNoWall = "its wall is not on this floor.";

    void run()
    {
        for (const Point& p : src.points) {
            if (isAnchor(p.id)) continue;
            Point copy = p;
            copy.id = mapId(p.id, kPointIdPrefix);
            copy.x += offset.x;
            copy.y += offset.y;
            floor.points.push_back(copy);
            made(ObjectKind::Point, copy.id);
        }
        for (const Wall& w : src.walls) {
            if (isAnchor(w.id)) continue;
            Wall copy = w;
            copy.id = mapId(w.id, kWallIdPrefix);
            copy.from = mapped(w.from);
            copy.to = mapped(w.to);
            for (CladdingZone& zone : copy.cladding) zone.id = mapId(zone.id, kCladdingIdPrefix);
            floor.walls.push_back(copy);
            made(ObjectKind::Wall, copy.id);
        }
        for (const Room& r : src.rooms) {
            if (isAnchor(r.id)) continue;
            Room copy = r;
            copy.id = mapId(r.id, kRoomIdPrefix);
            for (Id& wallId : copy.walls) wallId = mapped(wallId);
            floor.rooms.push_back(copy);
            made(ObjectKind::Room, copy.id);
        }
        pasteOpenings();
        pasteItems();
        for (const Stair& s : src.stairs) {
            if (isAnchor(s.id)) continue;
            Stair copy = s;
            copy.id = mapId(s.id, kStairIdPrefix);
            copy.x += offset.x;
            copy.y += offset.y;
            if (copy.toFloor && !findFloor(plan, *copy.toFloor)) copy.toFloor.reset();
            floor.stairs.push_back(copy);
            made(ObjectKind::Stair, copy.id);
        }
        for (const LightMarker& l : src.lights) {
            LightMarker copy = l;
            copy.id = mapId(l.id, kLightIdPrefix);
            copy.x += offset.x;
            copy.y += offset.y;
            copy.room.reset();
            floor.lights.push_back(copy);
            made(ObjectKind::Light, copy.id);
        }
        for (const LightStrip& s : src.lightStrips) {
            LightStrip copy = s;
            if (copy.stair) {
                if (isAnchor(*copy.stair) && !findStair(floor, *copy.stair)) {
                    skip(ObjectKind::LightStrip, s.id, "its stair is not on this floor.");
                    continue;
                }
                copy.stair = mapped(*copy.stair);
            }
            copy.id = mapId(s.id, kLightStripIdPrefix);
            detail::shiftPoints(copy.points, offset);
            floor.lightStrips.push_back(copy);
            made(ObjectKind::LightStrip, copy.id);
        }
        for (const Canopy& c : src.canopies) {
            Canopy copy = c;
            copy.id = mapId(c.id, kCanopyIdPrefix);
            detail::shiftPoints(copy.outline, offset);
            floor.canopies.push_back(copy);
            made(ObjectKind::Canopy, copy.id);
        }
        for (const Deck& d : src.decks) {
            if (isAnchor(d.id)) continue;
            Deck copy = d;
            copy.id = mapId(d.id, kDeckIdPrefix);
            detail::shiftPoints(copy.outline, offset);
            floor.decks.push_back(copy);
            made(ObjectKind::Deck, copy.id);
        }
        for (const Railing& r : src.railings) {
            Railing copy = r;
            if (copy.host) {
                if (isAnchor(*copy.host) && !findDeck(floor, *copy.host)) {
                    skip(ObjectKind::Railing, r.id, "the deck it stands on is not on this floor.");
                    continue;
                }
                copy.host = mapped(*copy.host);
            }
            copy.id = mapId(r.id, kRailingIdPrefix);
            detail::shiftPoints(copy.points, offset);
            floor.railings.push_back(copy);
            made(ObjectKind::Railing, copy.id);
        }
        for (const Dormer& d : src.dormers) {
            Dormer copy = d;
            copy.id = mapId(d.id, kDormerIdPrefix);
            copy.x += offset.x;
            copy.y += offset.y;
            floor.dormers.push_back(copy);
            made(ObjectKind::Dormer, copy.id);
        }
        pasteCladding();
        pasteWallParts();
        for (const Column& c : src.columns) {
            Column copy = c;
            copy.id = mapId(c.id, kColumnIdPrefix);
            copy.x += offset.x;
            copy.y += offset.y;
            floor.columns.push_back(copy);
            made(ObjectKind::Column, copy.id);
        }
        for (const Pergola& p : src.pergolas) {
            Pergola copy = p;
            copy.id = mapId(p.id, kPergolaIdPrefix);
            detail::shiftPoints(copy.outline, offset);
            floor.pergolas.push_back(copy);
            made(ObjectKind::Pergola, copy.id);
        }
        pasteAwnings();
        pasteBands();
        for (const LightWell& w : src.lightWells) {
            LightWell copy = w;
            copy.id = mapId(w.id, kLightWellIdPrefix);
            detail::shiftPoints(copy.outline, offset);
            floor.lightWells.push_back(copy);
            made(ObjectKind::LightWell, copy.id);
        }
        pasteBayWindows();
        for (const FloorVoid& v : src.voids) {
            FloorVoid copy = v;
            copy.id = mapId(v.id, kFloorVoidIdPrefix);
            detail::shiftPoints(copy.outline, offset);
            if (copy.toFloor && !findFloor(plan, *copy.toFloor)) copy.toFloor.reset();
            floor.voids.push_back(copy);
            made(ObjectKind::FloorVoid, copy.id);
        }
        for (const FixtureSet& f : src.fixtures) {
            FixtureSet copy = f;
            if (isAnchor(f.room) && !findRoom(floor, f.room)) {
                skip(ObjectKind::FixtureSet, f.id, "its room is not on this floor.");
                continue;
            }
            copy.room = mapped(f.room);
            copy.id = mapId(f.id, kFixtureSetIdPrefix);
            if (copy.at) {
                copy.at->x += offset.x;
                copy.at->y += offset.y;
            }
            floor.fixtures.push_back(copy);
            made(ObjectKind::FixtureSet, copy.id);
        }
        for (const Shell& s : src.shells) {
            Shell copy = s;
            copy.id = mapId(s.id, kShellIdPrefix);
            detail::shiftPoints(copy.outline, offset);
            for (ShellOpening& o : copy.openings) o.id = mapId(o.id, kShellOpeningIdPrefix);
            floor.shells.push_back(copy);
            made(ObjectKind::Shell, copy.id);
        }
        pasteSite();
    }

    void pasteOpenings()
    {
        for (const Opening& o : src.openings) {
            if (!wallHere(o.wall)) {
                skip(ObjectKind::Opening, o.id, kNoWall);
                continue;
            }
            Opening copy = o;
            const bool onAnchor = isAnchor(o.wall);
            copy.wall = mapped(o.wall);
            copy.id = mapId(o.id, kOpeningIdPrefix);
            if (onAnchor) detail::slideOpening(floor, copy, offset);
            floor.openings.push_back(copy);
            made(ObjectKind::Opening, copy.id);
        }
    }

    void pasteItems()
    {
        for (const Item& i : src.items) {
            Item copy = i;
            if (i.wall && !wallHere(*i.wall)) {
                skip(ObjectKind::Item, i.id, kNoWall);
                continue;
            }
            const bool onAnchor = i.wall && isAnchor(*i.wall);
            if (i.wall) copy.wall = mapped(*i.wall);
            copy.id = mapId(i.id, kItemIdPrefix);
            if (copy.on) copy.on = mapId(*copy.on, kItemIdPrefix);
            copy.room.reset();
            if (onAnchor) {
                if (!detail::slideWallItem(floor, copy, offset)) {
                    skip(ObjectKind::Item, i.id, kNoWall);
                    continue;
                }
            } else {
                copy.x += offset.x;
                copy.y += offset.y;
            }
            floor.items.push_back(copy);
            made(ObjectKind::Item, copy.id);
        }
    }

    // Cladding zones copied alone go on the wall with the same id.
    void pasteCladding()
    {
        for (const Wall& w : src.walls) {
            if (!isAnchor(w.id)) continue;
            for (const CladdingZone& z : w.cladding) {
                Wall* target = findWall(floor, w.id);
                if (!target) {
                    skip(ObjectKind::Cladding, z.id, kNoWall);
                    continue;
                }
                CladdingZone copy = z;
                copy.id = mapId(z.id, kCladdingIdPrefix);
                const double length = wallLength(floor, *target);
                detail::slideSpan(copy.start, copy.end, detail::alongWall(floor, *target, (copy.start + copy.end) / 2.0, offset),
                                  length);
                target->cladding.push_back(copy);
                made(ObjectKind::Cladding, copy.id);
            }
        }
    }

    void pasteWallParts()
    {
        for (const SlatScreen& s : src.slatScreens) {
            if (!wallHere(s.wall)) {
                skip(ObjectKind::SlatScreen, s.id, kNoWall);
                continue;
            }
            SlatScreen copy = s;
            copy.wall = mapped(s.wall);
            copy.id = mapId(s.id, kSlatScreenIdPrefix);
            if (isAnchor(s.wall)) {
                if (const Wall* wall = findWall(floor, copy.wall)) {
                    detail::slideOptionalSpan(floor, *wall, copy.start, copy.end, offset);
                }
            }
            floor.slatScreens.push_back(copy);
            made(ObjectKind::SlatScreen, copy.id);
        }
    }

    void pasteAwnings()
    {
        for (const Awning& a : src.awnings) {
            if (!wallHere(a.wall)) {
                skip(ObjectKind::Awning, a.id, kNoWall);
                continue;
            }
            Awning copy = a;
            copy.wall = mapped(a.wall);
            copy.id = mapId(a.id, kAwningIdPrefix);
            if (isAnchor(a.wall)) {
                if (const Wall* wall = findWall(floor, copy.wall)) {
                    detail::slideOptionalSpan(floor, *wall, copy.start, copy.end, offset);
                }
            }
            floor.awnings.push_back(copy);
            made(ObjectKind::Awning, copy.id);
        }
    }

    void pasteBands()
    {
        for (const FacadeBand& b : src.bands) {
            FacadeBand copy = b;
            copy.walls.clear();
            for (const Id& wallId : b.walls) {
                if (isAnchor(wallId) && !findWall(floor, wallId)) continue;
                copy.walls.push_back(mapped(wallId));
            }
            if (!b.walls.empty() && copy.walls.empty()) {
                skip(ObjectKind::Band, b.id, kNoWall);
                continue;
            }
            copy.id = mapId(b.id, kBandIdPrefix);
            floor.bands.push_back(copy);
            made(ObjectKind::Band, copy.id);
        }
    }

    void pasteBayWindows()
    {
        for (const BayWindow& b : src.bayWindows) {
            if (!wallHere(b.wall)) {
                skip(ObjectKind::BayWindow, b.id, kNoWall);
                continue;
            }
            BayWindow copy = b;
            copy.wall = mapped(b.wall);
            copy.id = mapId(b.id, kBayWindowIdPrefix);
            if (isAnchor(b.wall)) {
                if (const Wall* wall = findWall(floor, copy.wall)) {
                    double start = copy.offset - copy.width / 2.0;
                    double end = copy.offset + copy.width / 2.0;
                    detail::slideSpan(start, end, detail::alongWall(floor, *wall, copy.offset, offset), wallLength(floor, *wall));
                    copy.offset = (start + end) / 2.0;
                }
            }
            if (copy.toFloor && !findFloor(plan, *copy.toFloor)) copy.toFloor.reset();
            floor.bayWindows.push_back(copy);
            made(ObjectKind::BayWindow, copy.id);
        }
    }

    // Site objects belong to the ground level floor only.
    void pasteSite()
    {
        const bool onGround = !plan.floors.empty() && groundLevelFloor(plan).id == floor.id;
        for (const SiteBoundary& b : clip.plan.site.boundaries) {
            if (!onGround) {
                skip(ObjectKind::Site, b.id, "site objects go on the ground floor.");
                continue;
            }
            SiteBoundary copy = b;
            copy.id = mapId(b.id, kBoundaryIdPrefix);
            detail::shiftPoints(copy.points, offset);
            for (Gate& gate : copy.gates) gate.id = mapId(gate.id, kGateIdPrefix);
            plan.site.boundaries.push_back(copy);
            made(ObjectKind::Site, copy.id);
        }
        for (const SiteSurface& s : clip.plan.site.surfaces) {
            if (!onGround) {
                skip(ObjectKind::Site, s.id, "site objects go on the ground floor.");
                continue;
            }
            SiteSurface copy = s;
            copy.id = mapId(s.id, kSiteSurfaceIdPrefix);
            detail::shiftPoints(copy.outline, offset);
            plan.site.surfaces.push_back(copy);
            made(ObjectKind::Site, copy.id);
        }
    }

    // Gives every pasted item and light the room it stands in.
    void findRooms()
    {
        std::vector<Id> itemRooms;
        std::vector<Id> lightRooms;
        {
            RoomShapeScope scope(floor);
            for (const ObjectRef& ref : pasted) {
                if (ref.kind == ObjectKind::Item) {
                    if (const Item* item = findItem(floor, ref.id)) itemRooms.push_back(roomAt(floor, {item->x, item->y}));
                } else if (ref.kind == ObjectKind::Light) {
                    if (const LightMarker* light = findLight(floor, ref.id)) lightRooms.push_back(roomAt(floor, {light->x, light->y}));
                }
            }
        }
        std::size_t itemIndex = 0;
        std::size_t lightIndex = 0;
        for (const ObjectRef& ref : pasted) {
            if (ref.kind == ObjectKind::Item) {
                if (Item* item = findItem(floor, ref.id)) {
                    const Id& room = itemRooms[itemIndex++];
                    if (room.empty()) item->room.reset(); else item->room = room;
                }
            } else if (ref.kind == ObjectKind::Light) {
                if (LightMarker* light = findLight(floor, ref.id)) {
                    const Id& room = lightRooms[lightIndex++];
                    if (room.empty()) light->room.reset(); else light->room = room;
                }
            }
        }
    }
};

}

PasteObjectsCommand::PasteObjectsCommand(PlanClip clip, Id floor, Vec2 offset, std::string name)
    : clip_(std::move(clip)), floor_(std::move(floor)), offset_(offset), name_(std::move(name))
{
}

std::string PasteObjectsCommand::name() const
{
    return name_;
}

// Adds the clip's objects to the floor with new ids, or refuses and leaves the plan as it was.
Status PasteObjectsCommand::apply(Project& project)
{
    if (!std::isfinite(offset_.x) || !std::isfinite(offset_.y)) {
        return fail(ErrorCode::InvalidValue, "The offset must be finite numbers.");
    }
    if (clip_.plan.floors.size() != 1) return fail(ErrorCode::InvalidValue, "The clip holds no objects to paste.");
    Floor* floor = findFloor(project.plan, floor_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floor_ + ".");
    floorBefore_ = *floor;
    siteBefore_ = project.plan.site;
    pasted_.clear();
    skipped_.clear();
    const auto restore = [&] {
        *floor = floorBefore_;
        project.plan.site = siteBefore_;
    };
    Pasting pasting(project.plan, *floor, clip_, offset_, newIds_, pasted_, skipped_);
    pasting.run();
    if (pasted_.empty()) {
        restore();
        std::string message = "Nothing in the clip can be pasted here.";
        if (!skipped_.empty()) message += " " + skipped_.front();
        return fail(ErrorCode::InvalidValue, message);
    }
    pasting.findRooms();
    if (const Status s = checkPlan(project.plan); !s.ok()) {
        restore();
        return s;
    }
    changes_ = Change::Content;
    return {};
}

// Puts the floor and the site back as they were.
void PasteObjectsCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floor_);
    if (!floor) return;
    *floor = floorBefore_;
    project.plan.site = siteBefore_;
}

unsigned PasteObjectsCommand::changes() const
{
    return changes_ != 0 ? changes_ : Change::Content;
}

Id PasteObjectsCommand::floorId() const
{
    return floor_;
}

// Copies the objects and builds their paste on their own floor.
DuplicateBuild makeDuplicateCommand(const Plan& plan, std::span<const Id> ids, Vec2 offset)
{
    DuplicateBuild build;
    ClipBuild copy = copyObjects(plan, ids);
    build.status = copy.status;
    if (!copy.status.ok()) return build;
    const Id floor = copy.clip.fromFloor;
    build.command = std::make_unique<PasteObjectsCommand>(std::move(copy.clip), floor, offset, "Duplicate");
    return build;
}

}

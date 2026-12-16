#include "plynth/core/commands/MoveObjectsCommands.h"

#include "CommandSupport.h"
#include "MoveSupport.h"

#include "plynth/core/Openings.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/Site.h"
#include "plynth/core/Stacking.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace plynth {

namespace {

// What a move makes: the floor and the site as they will be.
struct MoveResult {
    Status status;
    Id floorId;
    Floor floor;
    Site site;
    std::vector<ObjectRef> moved;
};

// Slides a listed gate along the straight piece of its boundary it stands on.
void slideGate(SiteBoundary& boundary, Gate& gate, Vec2 delta)
{
    const BoundaryLine line = boundaryLine(boundary);
    if (line.points.size() < 2) return;
    const double half = gate.width / 2.0;
    const std::optional<std::size_t> piece = linePieceHolding(line, gate.offset - half, gate.offset + half);
    if (!piece) return;
    const Vec2 a = line.points[*piece];
    const Vec2 b = line.points[(*piece + 1) % line.points.size()];
    const double length = line.lengths[*piece];
    if (!(length > 0.0)) return;
    const double shift = ((b.x - a.x) * delta.x + (b.y - a.y) * delta.y) / length;
    const double lowest = line.starts[*piece] + half;
    const double highest = line.starts[*piece] + length - half;
    if (highest < lowest) return;
    gate.offset = std::clamp(gate.offset + shift, lowest, highest);
}

// Works out the moved floor and site, or why the move is refused. Never changes the plan.
MoveResult computeMove(const Plan& plan, std::span<const Id> ids, Vec2 offset)
{
    MoveResult out;
    if (ids.empty()) {
        out.status = fail(ErrorCode::InvalidValue, "Nothing is chosen to move.");
        return out;
    }
    if (!std::isfinite(offset.x) || !std::isfinite(offset.y)) {
        out.status = fail(ErrorCode::InvalidValue, "The offset must be finite numbers.");
        return out;
    }
    std::vector<ObjectRef> refs;
    for (const Id& id : ids) {
        const std::optional<ObjectRef> ref = findObject(plan, id);
        if (!ref) {
            out.status = fail(ErrorCode::NotFound, "There is no plan object with the id " + id + ".");
            return out;
        }
        if (std::find(refs.begin(), refs.end(), *ref) == refs.end()) refs.push_back(*ref);
    }
    Id floorId;
    for (const ObjectRef& ref : refs) {
        if (ref.kind == ObjectKind::Site) continue;
        if (floorId.empty()) floorId = ref.floor;
        if (ref.floor != floorId) {
            out.status = fail(ErrorCode::InvalidValue, "The objects are on different floors. Move the objects of one floor at a time.");
            return out;
        }
    }
    if (floorId.empty()) floorId = groundLevelFloor(plan).id;
    const Floor* source = findFloor(plan, floorId);
    if (!source) {
        out.status = fail(ErrorCode::NotFound, "There is no floor " + floorId + ".");
        return out;
    }

    Floor f = *source;
    Site site = plan.site;
    std::set<Id> listed;
    std::set<Id> siteListed;
    std::vector<Id> gates;
    for (const ObjectRef& ref : refs) {
        if (ref.kind != ObjectKind::Site) {
            listed.insert(ref.id);
        } else if (findGate(plan, ref.id)) {
            gates.push_back(ref.id);
        } else {
            siteListed.insert(ref.id);
        }
    }

    std::set<Id> points;
    for (const Point& p : f.points) {
        if (listed.count(p.id)) points.insert(p.id);
    }
    for (const Wall& w : f.walls) {
        if (listed.count(w.id)) {
            points.insert(w.from);
            points.insert(w.to);
        }
    }
    for (const Room& r : f.rooms) {
        if (!listed.count(r.id)) continue;
        for (const Id& wallId : r.walls) {
            if (const Wall* w = findWall(f, wallId)) {
                points.insert(w->from);
                points.insert(w->to);
            }
        }
    }
    const auto translated = [&](const Wall& w) { return points.count(w.from) != 0 && points.count(w.to) != 0; };
    const auto wallTranslated = [&](const Id& wallId) {
        const Wall* w = findWall(f, wallId);
        return w != nullptr && translated(*w);
    };
    for (Point& p : f.points) {
        if (!points.count(p.id)) continue;
        p.x += offset.x;
        p.y += offset.y;
    }

    std::set<Id> itemsMoving;
    for (const Item& i : f.items) {
        if (!listed.count(i.id)) continue;
        itemsMoving.insert(i.id);
        for (const Id& stacked : itemsStackedOn(f, i.id)) itemsMoving.insert(stacked);
    }
    std::vector<Id> movedItems;
    for (Item& item : f.items) {
        if (!itemsMoving.count(item.id)) continue;
        if (item.wall && !wallTranslated(*item.wall)) {
            detail::slideWallItem(f, item, offset);
        } else {
            item.x += offset.x;
            item.y += offset.y;
        }
        movedItems.push_back(item.id);
    }
    for (Item& item : f.items) {
        if (!itemsMoving.count(item.id) || !item.on || itemsMoving.count(*item.on)) continue;
        const Item* lower = findItem(f, *item.on);
        if (!lower || !footprintHoldsPoint(*lower, {item.x, item.y})) {
            item.on.reset();
            item.z = 0.0;
        }
    }

    for (Opening& o : f.openings) {
        if (!listed.count(o.id)) continue;
        if (!wallTranslated(o.wall)) detail::slideOpening(f, o, offset);
    }
    for (Wall& w : f.walls) {
        if (translated(w)) continue;
        for (CladdingZone& z : w.cladding) {
            if (!listed.count(z.id)) continue;
            detail::slideSpan(z.start, z.end, detail::alongWall(f, w, (z.start + z.end) / 2.0, offset), wallLength(f, w));
        }
    }
    for (SlatScreen& s : f.slatScreens) {
        const Wall* w = findWall(f, s.wall);
        if (listed.count(s.id) && w && !translated(*w)) detail::slideOptionalSpan(f, *w, s.start, s.end, offset);
    }
    for (Awning& a : f.awnings) {
        const Wall* w = findWall(f, a.wall);
        if (listed.count(a.id) && w && !translated(*w)) detail::slideOptionalSpan(f, *w, a.start, a.end, offset);
    }
    for (BayWindow& b : f.bayWindows) {
        const Wall* w = findWall(f, b.wall);
        if (!listed.count(b.id) || !w || translated(*w)) continue;
        double start = b.offset - b.width / 2.0;
        double end = b.offset + b.width / 2.0;
        detail::slideSpan(start, end, detail::alongWall(f, *w, b.offset, offset), wallLength(f, *w));
        b.offset = (start + end) / 2.0;
    }

    std::vector<Id> movedLights;
    for (Stair& s : f.stairs) {
        if (!listed.count(s.id)) continue;
        s.x += offset.x;
        s.y += offset.y;
    }
    for (LightMarker& l : f.lights) {
        if (!listed.count(l.id)) continue;
        l.x += offset.x;
        l.y += offset.y;
        movedLights.push_back(l.id);
    }
    for (LightStrip& s : f.lightStrips) {
        if (listed.count(s.id)) detail::shiftPoints(s.points, offset);
    }
    for (Canopy& c : f.canopies) {
        if (listed.count(c.id)) detail::shiftPoints(c.outline, offset);
    }
    for (Deck& d : f.decks) {
        if (listed.count(d.id)) detail::shiftPoints(d.outline, offset);
    }
    for (Railing& r : f.railings) {
        if (listed.count(r.id)) detail::shiftPoints(r.points, offset);
    }
    for (Dormer& d : f.dormers) {
        if (!listed.count(d.id)) continue;
        d.x += offset.x;
        d.y += offset.y;
    }
    for (Column& c : f.columns) {
        if (!listed.count(c.id)) continue;
        c.x += offset.x;
        c.y += offset.y;
    }
    for (Pergola& p : f.pergolas) {
        if (listed.count(p.id)) detail::shiftPoints(p.outline, offset);
    }
    for (LightWell& w : f.lightWells) {
        if (listed.count(w.id)) detail::shiftPoints(w.outline, offset);
    }
    for (FloorVoid& v : f.voids) {
        if (listed.count(v.id)) detail::shiftPoints(v.outline, offset);
    }
    for (FixtureSet& s : f.fixtures) {
        if (!listed.count(s.id) || !s.at) continue;
        s.at->x += offset.x;
        s.at->y += offset.y;
    }
    for (Shell& s : f.shells) {
        if (listed.count(s.id)) detail::shiftPoints(s.outline, offset);
    }

    for (SiteBoundary& b : site.boundaries) {
        if (siteListed.count(b.id)) {
            detail::shiftPoints(b.points, offset);
            continue;
        }
        for (Gate& g : b.gates) {
            if (std::find(gates.begin(), gates.end(), g.id) != gates.end()) slideGate(b, g, offset);
        }
    }
    for (SiteSurface& s : site.surfaces) {
        if (siteListed.count(s.id)) detail::shiftPoints(s.outline, offset);
    }

    std::vector<std::pair<Id, Id>> rooms;
    {
        RoomShapeScope scope(f);
        for (const Item& i : f.items) {
            if (std::find(movedItems.begin(), movedItems.end(), i.id) != movedItems.end()) rooms.emplace_back(i.id, roomAt(f, {i.x, i.y}));
        }
        for (const LightMarker& l : f.lights) {
            if (std::find(movedLights.begin(), movedLights.end(), l.id) != movedLights.end()) rooms.emplace_back(l.id, roomAt(f, {l.x, l.y}));
        }
    }
    for (const auto& [id, room] : rooms) {
        if (Item* item = findItem(f, id)) {
            if (room.empty()) item->room.reset(); else item->room = room;
        } else if (LightMarker* light = findLight(f, id)) {
            if (room.empty()) light->room.reset(); else light->room = room;
        }
    }

    for (const Wall& w : f.walls) {
        if (!points.count(w.from) && !points.count(w.to)) continue;
        const Point* a = findPoint(f, w.from);
        const Point* b = findPoint(f, w.to);
        if (!a || !b) continue;
        if (const Status s = detail::checkCurveLimits(positionOf(*a), positionOf(*b), w.bulge, w.thickness, w.id); !s.ok()) {
            out.status = fail(s.code, "The move was refused. " + s.message);
            return out;
        }
    }
    std::set<Id> problemsBefore;
    for (const OpeningProblem& p : openingProblems(*source)) problemsBefore.insert(p.opening);
    for (const OpeningProblem& p : openingProblems(f)) {
        if (problemsBefore.count(p.opening)) continue;
        out.status = fail(ErrorCode::InvalidValue, "The move was refused. " + p.status.message);
        return out;
    }
    Plan after = plan;
    if (Floor* target = findFloor(after, floorId)) *target = f;
    after.site = site;
    if (const Status s = checkPlan(after); !s.ok()) {
        out.status = fail(s.code, "The move was refused. " + s.message, s.where);
        return out;
    }

    out.floorId = floorId;
    out.floor = std::move(f);
    out.site = std::move(site);
    out.moved = std::move(refs);
    return out;
}

// Moves objects by an offset. Undo puts the floor and the site back as they were.
class MoveObjectsCommand : public Command {
public:
    MoveObjectsCommand(std::vector<Id> ids, Vec2 offset, Id floorId) : ids_(std::move(ids)), offset_(offset), floorId_(std::move(floorId)) {}

    std::string name() const override { return "Move"; }

    Status apply(Project& project) override
    {
        MoveResult result = computeMove(project.plan, ids_, offset_);
        if (!result.status.ok()) return result.status;
        Floor* floor = findFloor(project.plan, result.floorId);
        if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + result.floorId + ".");
        floorBefore_ = *floor;
        siteBefore_ = project.plan.site;
        *floor = std::move(result.floor);
        project.plan.site = std::move(result.site);
        return {};
    }

    void undo(Project& project) override
    {
        Floor* floor = findFloor(project.plan, floorId_);
        if (!floor) return;
        *floor = floorBefore_;
        project.plan.site = siteBefore_;
    }

    unsigned changes() const override { return Change::Content; }
    Id floorId() const override { return floorId_; }

private:
    std::vector<Id> ids_;
    Vec2 offset_;
    Id floorId_;
    Floor floorBefore_;
    Site siteBefore_;
};

}

// Checks the move on a copy of the plan and builds the command that makes it.
MoveBuild makeMoveCommand(const Plan& plan, std::span<const Id> ids, Vec2 offset)
{
    MoveBuild build;
    MoveResult result = computeMove(plan, ids, offset);
    build.status = result.status;
    if (!result.status.ok()) return build;
    build.command = std::make_unique<MoveObjectsCommand>(std::vector<Id>(ids.begin(), ids.end()), offset, result.floorId);
    build.moved = std::move(result.moved);
    return build;
}

}

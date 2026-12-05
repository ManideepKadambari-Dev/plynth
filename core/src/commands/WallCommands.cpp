#include "plynth/core/commands/WallCommands.h"

#include "plynth/core/commands/PointCommands.h"
#include "plynth/core/Columns.h"
#include "plynth/core/CurtainWalls.h"
#include "plynth/core/Items.h"
#include "plynth/core/LogWalls.h"
#include "plynth/core/WallGeometry.h"
#include "plynth/core/Openings.h"

#include "CommandSupport.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <utility>

namespace plynth {

namespace {

// Merges a new wall with the straight walls it meets at the end points that already existed. At each such end
// exactly one other wall must end there and checkJoinWalls must accept the pair; the older wall is kept. The
// applied joins are added to joins. Returns the id of the wall that remains.
Id mergeAtEnds(Project& project, const Floor& floor, const Id& newWall, const Id& fromId, bool fromExisting,
               const Id& toId, bool toExisting, std::vector<std::unique_ptr<Command>>& joins,
               std::vector<Id>& removedWalls, std::vector<Id>& removedPoints)
{
    Id current = newWall;
    const auto mergeAt = [&](const Id& pointId) {
        std::vector<Id> others;
        for (const Wall& w : floor.walls) {
            if (w.id != current && (w.from == pointId || w.to == pointId)) others.push_back(w.id);
        }
        if (others.size() != 1) return;
        const bool currentIsNew = current == newWall;
        const Id keep = currentIsNew ? others[0] : current;
        const Id drop = currentIsNew ? current : others[0];
        if (!checkJoinWalls(floor, keep, drop).ok()) return;
        auto join = std::make_unique<JoinWallsCommand>(keep, drop);
        if (!join->apply(project).ok()) return;
        removedWalls.push_back(join->removedWallId());
        removedPoints.push_back(join->removedPointId());
        joins.push_back(std::move(join));
        current = keep;
    };
    if (fromExisting) mergeAt(fromId);
    if (toExisting) mergeAt(toId);
    return current;
}

}

AddWallCommand::AddWallCommand(Id fromPointId, Id toPointId, double thickness, std::optional<double> height)
{
    wall_.from = std::move(fromPointId);
    wall_.to = std::move(toPointId);
    wall_.thickness = thickness;
    wall_.height = height;
}

// The id of the new wall, empty until the first apply.
const Id& AddWallCommand::wallId() const
{
    return resultId_.empty() ? wall_.id : resultId_;
}

// Turns merging with straight walls at the ends on or off.
void AddWallCommand::setMergeWalls(bool merge)
{
    mergeWalls_ = merge;
}

// The walls removed by merging in the last apply.
const std::vector<Id>& AddWallCommand::mergedAwayWallIds() const
{
    return mergedWallIds_;
}

// The points removed by merging in the last apply.
const std::vector<Id>& AddWallCommand::mergedAwayPointIds() const
{
    return mergedPointIds_;
}

std::string AddWallCommand::name() const
{
    return "Add wall";
}

// Adds the wall after checking its points, with a new id on the first call and the same id on redo.
Status AddWallCommand::apply(Project& project)
{
    Floor* fromFloor = detail::floorOfPoint(project.plan, wall_.from);
    if (!fromFloor) return fail(ErrorCode::NotFound, "There is no point " + wall_.from + ".");
    Floor* toFloor = detail::floorOfPoint(project.plan, wall_.to);
    if (!toFloor) return fail(ErrorCode::NotFound, "There is no point " + wall_.to + ".");
    if (wall_.from == wall_.to) return fail(ErrorCode::InvalidValue, "A wall needs two different points.");
    if (fromFloor != toFloor) return fail(ErrorCode::InvalidValue, "The two points are on different floors.");
    if (!detail::isPositive(wall_.thickness)) {
        return fail(ErrorCode::InvalidValue, "The wall thickness must be a number above zero.");
    }
    if (wall_.height && !detail::isPositive(*wall_.height)) {
        return fail(ErrorCode::InvalidValue, "The wall height must be a number above zero.");
    }
    for (const Wall& w : fromFloor->walls) {
        const bool same = (w.from == wall_.from && w.to == wall_.to) || (w.from == wall_.to && w.to == wall_.from);
        if (same) return fail(ErrorCode::AlreadyExists, "The wall " + w.id + " already joins these two points.");
    }
    Wall w = wall_;
    if (w.id.empty()) {
        w.id = newId(project.plan, kWallIdPrefix);
    } else if (idInUse(project.plan, w.id)) {
        return fail(ErrorCode::AlreadyExists, "The id " + w.id + " is already used.");
    }
    wall_.id = w.id;
    floorId_ = fromFloor->id;
    fromFloor->walls.push_back(std::move(w));

    for (std::size_t i = 0; i < joins_.size(); ++i) {
        if (!joins_[i]->apply(project).ok()) {
            for (std::size_t j = i; j-- > 0;) joins_[j]->undo(project);
            std::erase_if(fromFloor->walls, [&](const Wall& x) { return x.id == wall_.id; });
            return fail(ErrorCode::InvalidValue, "The merged walls could not be joined again.");
        }
    }
    if (joins_.empty() && mergeWalls_ && resultId_.empty()) {
        mergedWallIds_.clear();
        mergedPointIds_.clear();
        resultId_ = mergeAtEnds(project, *fromFloor, wall_.id, wall_.from, true, wall_.to, true, joins_,
                                mergedWallIds_, mergedPointIds_);
        if (joins_.empty()) resultId_.clear();
    }
    return {};
}

// Removes the wall that apply added, after undoing any merge.
void AddWallCommand::undo(Project& project)
{
    for (std::size_t i = joins_.size(); i-- > 0;) joins_[i]->undo(project);
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    std::erase_if(floor->walls, [&](const Wall& w) { return w.id == wall_.id; });
}

unsigned AddWallCommand::changes() const
{
    return Change::Walls;
}

Id AddWallCommand::floorId() const
{
    return floorId_;
}

RemoveWallCommand::RemoveWallCommand(Id wallId) : wallId_(std::move(wallId)) {}

std::string RemoveWallCommand::name() const
{
    return "Remove wall";
}

// Removes the wall unless a room or an opening uses it, remembering its place in the list.
Status RemoveWallCommand::apply(Project& project)
{
    Floor* floor = detail::floorOfWall(project.plan, wallId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no wall " + wallId_ + ".");
    for (const Room& r : floor->rooms) {
        if (std::find(r.walls.begin(), r.walls.end(), wallId_) != r.walls.end()) {
            return fail(ErrorCode::InUse, "The wall " + wallId_ + " is used by the room " + r.id + ".");
        }
    }
    for (const Opening& o : floor->openings) {
        if (o.wall == wallId_) return fail(ErrorCode::InUse, "The wall " + wallId_ + " has the opening " + o.id + " on it.");
    }
    for (const Item& i : floor->items) {
        if (i.wall == wallId_) return fail(ErrorCode::InUse, "The wall " + wallId_ + " has the item " + i.id + " mounted on it.");
    }
    for (const SlatScreen& s : floor->slatScreens) {
        if (s.wall == wallId_) return fail(ErrorCode::InUse, "The wall " + wallId_ + " has the slat screen " + s.id + " before it.");
    }
    for (const Awning& a : floor->awnings) {
        if (a.wall == wallId_) return fail(ErrorCode::InUse, "The wall " + wallId_ + " has the awning " + a.id + " on it.");
    }
    for (const BayWindow& b : floor->bayWindows) {
        if (b.wall == wallId_) return fail(ErrorCode::InUse, "The wall " + wallId_ + " has the bay window " + b.id + " on it.");
    }
    const auto it = std::find_if(floor->walls.begin(), floor->walls.end(), [&](const Wall& w) { return w.id == wallId_; });
    floorId_ = floor->id;
    index_ = static_cast<std::size_t>(it - floor->walls.begin());
    removed_ = *it;
    floor->walls.erase(it);
    return {};
}

// Puts the wall back at its old place.
void RemoveWallCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    const std::size_t at = std::min(index_, floor->walls.size());
    floor->walls.insert(floor->walls.begin() + static_cast<std::ptrdiff_t>(at), removed_);
}

unsigned RemoveWallCommand::changes() const
{
    return Change::Walls;
}

Id RemoveWallCommand::floorId() const
{
    return floorId_;
}

SetWallThicknessCommand::SetWallThicknessCommand(Id wallId, double thickness, int mergeKey)
    : wallId_(std::move(wallId)), thickness_(thickness), mergeKey_(mergeKey)
{
}

std::string SetWallThicknessCommand::name() const
{
    return "Set wall thickness";
}

// Sets the thickness, remembering the old one.
Status SetWallThicknessCommand::apply(Project& project)
{
    Floor* floor = detail::floorOfWall(project.plan, wallId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no wall " + wallId_ + ".");
    if (!detail::isPositive(thickness_)) {
        return fail(ErrorCode::InvalidValue, "The wall thickness must be a number above zero.");
    }
    Wall* wall = findWall(*floor, wallId_);
    const Point* a = findPoint(*floor, wall->from);
    const Point* b = findPoint(*floor, wall->to);
    if (a && b) {
        if (Status s = detail::checkCurveLimits(positionOf(*a), positionOf(*b), wall->bulge, thickness_, wall->id); !s.ok()) return s;
    }
    floorId_ = floor->id;
    previous_ = wall->thickness;
    wall->thickness = thickness_;
    return {};
}

// Puts the old thickness back.
void SetWallThicknessCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    if (Wall* wall = findWall(*floor, wallId_)) wall->thickness = previous_;
}

unsigned SetWallThicknessCommand::changes() const
{
    return Change::Walls;
}

Id SetWallThicknessCommand::floorId() const
{
    return floorId_;
}

// Takes over the later thickness of the same wall in the same series of changes.
bool SetWallThicknessCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetWallThicknessCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->wallId_ != wallId_) return false;
    thickness_ = other->thickness_;
    return true;
}

SplitWallCommand::SplitWallCommand(Id wallId, double offset) : wallId_(std::move(wallId)), offset_(offset) {}

// The new point, empty until the first apply.
const Id& SplitWallCommand::newPointId() const
{
    return newPointId_;
}

// The new wall, empty until the first apply.
const Id& SplitWallCommand::newWallId() const
{
    return newWallId_;
}

std::string SplitWallCommand::name() const
{
    return "Split wall";
}

// Cuts the wall at the offset: a new point, a new wall for the second half, rooms and openings updated.
Status SplitWallCommand::apply(Project& project)
{
    Floor* floor = detail::floorOfWall(project.plan, wallId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no wall " + wallId_ + ".");
    Wall* wall = findWall(*floor, wallId_);
    const WallCurve curve = wallCurve(*floor, *wall);
    if (!curve.valid) return fail(ErrorCode::NotFound, "The wall " + wallId_ + " has a missing point.");
    const double length = curve.length;
    if (!std::isfinite(offset_) || offset_ < kMinSplitDistance || offset_ > length - kMinSplitDistance) {
        return fail(ErrorCode::InvalidValue, "The split place must be inside the wall, away from both ends.");
    }
    for (const Opening& o : floor->openings) {
        if (o.wall != wallId_) continue;
        if (o.offset - o.width / 2.0 < offset_ && offset_ < o.offset + o.width / 2.0) {
            return fail(ErrorCode::InUse, "The opening " + o.id + " covers the place where the wall would be split.");
        }
    }

    const Id pointId = newPointId_.empty() ? newId(project.plan, kPointIdPrefix) : newPointId_;
    if (!newPointId_.empty() && idInUse(project.plan, pointId)) {
        return fail(ErrorCode::AlreadyExists, "The id " + pointId + " is already used.");
    }
    const Id secondId = newWallId_.empty() ? newId(project.plan, kWallIdPrefix) : newWallId_;
    if (!newWallId_.empty() && idInUse(project.plan, secondId)) {
        return fail(ErrorCode::AlreadyExists, "The id " + secondId + " is already used.");
    }

    std::vector<CladdingZone> firstZones;
    std::vector<CladdingZone> secondZones;
    std::vector<Id> zoneIds;
    std::optional<Plan> scratch;
    for (const CladdingZone& zone : wall->cladding) {
        if (zone.end <= offset_ + 1e-9) {
            firstZones.push_back(zone);
            continue;
        }
        CladdingZone tail = zone;
        tail.start = std::max(0.0, zone.start - offset_);
        tail.end = zone.end - offset_;
        if (zone.start < offset_ - 1e-9) {
            CladdingZone head = zone;
            head.end = offset_;
            firstZones.push_back(head);
            Id id;
            if (zoneIds.size() < newCladdingIds_.size()) {
                id = newCladdingIds_[zoneIds.size()];
                if (idInUse(project.plan, id)) return fail(ErrorCode::AlreadyExists, "The id " + id + " is already used.");
            } else {
                // A copy of the plan that holds the ids made so far, so the next new id differs from them.
                if (!scratch) scratch = project.plan;
                id = newId(*scratch, kCladdingIdPrefix);
                if (Floor* f = findFloor(*scratch, floor->id)) {
                    if (Wall* w = findWall(*f, wallId_)) {
                        CladdingZone mark;
                        mark.id = id;
                        w->cladding.push_back(mark);
                    }
                }
            }
            tail.id = id;
            zoneIds.push_back(id);
        }
        secondZones.push_back(tail);
    }

    previous_ = *floor;
    floorId_ = floor->id;
    newPointId_ = pointId;
    newWallId_ = secondId;
    newCladdingIds_ = zoneIds;

    const Vec2 splitAt = pointAlong(curve, offset_);
    Point middle;
    middle.id = pointId;
    middle.x = splitAt.x;
    middle.y = splitAt.y;
    const Id oldFrom = wall->from;
    const Id oldTo = wall->to;
    Wall second = *wall;
    second.id = secondId;
    second.from = pointId;
    second.cladding = std::move(secondZones);
    wall->to = pointId;
    wall->cladding = std::move(firstZones);
    if (curve.curved) {
        // Each part stays on the same circle: its bulge is the signed sagitta of its own sweep.
        const double sign = curve.bulge > 0.0 ? 1.0 : -1.0;
        const auto partBulge = [&](double partLength) {
            const double sweep = std::fabs(curve.sweep) * partLength / curve.length;
            const double bulge = sign * curve.radius * (1.0 - std::cos(sweep / 2.0));
            return std::fabs(bulge) < kMinBulge ? 0.0 : bulge;
        };
        wall->bulge = partBulge(offset_);
        second.bulge = partBulge(length - offset_);
    }
    floor->points.push_back(middle);
    floor->walls.push_back(second);

    for (Room& r : floor->rooms) {
        const auto it = std::find(r.walls.begin(), r.walls.end(), wallId_);
        if (it == r.walls.end()) continue;
        const auto touches = [&](const Id& otherId, const Id& pointId) {
            const Wall* o = findWall(*floor, otherId);
            return o && (o->from == pointId || o->to == pointId);
        };
        bool backwards = false;
        if (it + 1 != r.walls.end()) {
            backwards = touches(*(it + 1), oldFrom) && !touches(*(it + 1), oldTo);
        }
        if (!backwards && it != r.walls.begin()) {
            backwards = touches(*(it - 1), oldTo) && !touches(*(it - 1), oldFrom);
        }
        r.walls.insert(backwards ? it : it + 1, secondId);
    }
    for (Opening& o : floor->openings) {
        if (o.wall == wallId_ && o.offset >= offset_) {
            o.wall = secondId;
            o.offset -= offset_;
        }
    }
    for (Item& item : floor->items) {
        if (item.wall != wallId_) continue;
        const WallItemSpot spot = wallItemSpot(previous_, item);
        if (spot.valid && spot.offset >= offset_) item.wall = secondId;
    }
    return {};
}

// Puts the whole floor back as it was.
void SplitWallCommand::undo(Project& project)
{
    if (Floor* floor = findFloor(project.plan, floorId_)) *floor = previous_;
}

unsigned SplitWallCommand::changes() const
{
    return Change::Points | Change::Walls | Change::Rooms | Change::Openings | Change::Items;
}

Id SplitWallCommand::floorId() const
{
    return floorId_;
}

// A wall end that is an existing point.
WallEnd WallEnd::atPoint(Id pointId)
{
    WallEnd e;
    e.kind = Kind::Point;
    e.id = std::move(pointId);
    return e;
}

// A wall end on an existing wall.
WallEnd WallEnd::onWall(Id wallId, double offset)
{
    WallEnd e;
    e.kind = Kind::OnWall;
    e.id = std::move(wallId);
    e.offset = offset;
    return e;
}

// A wall end at a new point.
WallEnd WallEnd::newPoint(Vec2 position)
{
    WallEnd e;
    e.kind = Kind::NewPoint;
    e.position = position;
    return e;
}

// Turns what a position snapped to into a wall end.
WallEnd wallEndFromSnap(const SnapResult& snap)
{
    switch (snap.kind) {
    case SnapKind::Point: return WallEnd::atPoint(snap.pointId);
    case SnapKind::Wall: return WallEnd::onWall(snap.wallId, snap.wallOffset);
    default: return WallEnd::newPoint(snap.position);
    }
}

DrawWallCommand::DrawWallCommand(Id floorId, WallEnd from, WallEnd to, std::optional<double> thickness,
                                 std::optional<double> height, double unjoinedThickness)
    : floorId_(std::move(floorId)), from_(std::move(from)), to_(std::move(to)), thickness_(thickness), height_(height),
      unjoinedThickness_(unjoinedThickness)
{
}

// The new wall, empty until the first apply.
const Id& DrawWallCommand::wallId() const
{
    return wallId_;
}

const Id& DrawWallCommand::fromPointId() const
{
    return fromPointId_;
}

const Id& DrawWallCommand::toPointId() const
{
    return toPointId_;
}

const std::vector<Id>& DrawWallCommand::newPointIds() const
{
    return newPointIds_;
}

const std::vector<Id>& DrawWallCommand::splitWallIds() const
{
    return splitWallIds_;
}

const std::vector<Id>& DrawWallCommand::newRoomIds() const
{
    return newRoomIds_;
}

std::string DrawWallCommand::name() const
{
    return "Draw wall";
}

namespace {

// Where a wall end lands, or an error when the end is not usable on the floor.
Status endPosition(const Floor& floor, const Plan& plan, const WallEnd& end, Vec2& out)
{
    switch (end.kind) {
    case WallEnd::Kind::Point: {
        const Point* p = findPoint(floor, end.id);
        if (!p) {
            if (const Floor* other = findFloorContaining(plan, end.id); other && other != &floor) {
                return fail(ErrorCode::InvalidValue, "The point " + end.id + " is on another floor.");
            }
            return fail(ErrorCode::NotFound, "There is no point " + end.id + ".");
        }
        out = positionOf(*p);
        return {};
    }
    case WallEnd::Kind::OnWall: {
        const Wall* w = findWall(floor, end.id);
        if (!w) {
            if (const Floor* other = findFloorContaining(plan, end.id); other && other != &floor) {
                return fail(ErrorCode::InvalidValue, "The wall " + end.id + " is on another floor.");
            }
            return fail(ErrorCode::NotFound, "There is no wall " + end.id + ".");
        }
        const WallCurve curve = wallCurve(floor, *w);
        if (!curve.valid) return fail(ErrorCode::NotFound, "The wall " + end.id + " has a missing point.");
        if (!std::isfinite(end.offset)) {
            return fail(ErrorCode::InvalidValue, "The place on the wall " + end.id + " is not a number.");
        }
        out = pointAlong(curve, end.offset);
        return {};
    }
    case WallEnd::Kind::NewPoint:
        if (!std::isfinite(end.position.x) || !std::isfinite(end.position.y)) {
            return fail(ErrorCode::InvalidValue, "The wall end position must be finite numbers.");
        }
        out = end.position;
        return {};
    }
    return fail(ErrorCode::InvalidValue, "Unknown wall end.");
}

}

// Checks both ends, then builds and applies the steps one by one, undoing them all if one fails. Redo applies the
// same steps again so every id comes out the same.
Status DrawWallCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");

    if (!steps_.empty()) {
        for (std::size_t i = 0; i < steps_.size(); ++i) {
            const Status s = steps_[i]->apply(project);
            if (!s.ok()) {
                for (std::size_t j = i; j-- > 0;) steps_[j]->undo(project);
                return s;
            }
        }
        return {};
    }

    Vec2 fromAt;
    Vec2 toAt;
    if (const Status s = endPosition(*floor, project.plan, from_, fromAt); !s.ok()) return s;
    if (const Status s = endPosition(*floor, project.plan, to_, toAt); !s.ok()) return s;
    if (from_.kind == WallEnd::Kind::Point && to_.kind == WallEnd::Kind::Point && from_.id == to_.id) {
        return fail(ErrorCode::InvalidValue, "A wall needs two different points.");
    }
    if (from_.kind == WallEnd::Kind::OnWall && to_.kind == WallEnd::Kind::OnWall && from_.id == to_.id) {
        return fail(ErrorCode::InvalidValue, "A wall cannot run along the wall it ends on.");
    }
    if (distance(fromAt, toAt) < kMinSplitDistance) {
        return fail(ErrorCode::InvalidValue, "The wall would have no length.");
    }
    double thickness = unjoinedThickness_;
    if (thickness_) {
        thickness = *thickness_;
    } else if (const std::optional<double> joined = joinedThickness(*floor, from_)) {
        thickness = *joined;
    } else if (const std::optional<double> joinedEnd = joinedThickness(*floor, to_)) {
        thickness = *joinedEnd;
    }
    if (!detail::isPositive(thickness)) {
        return fail(ErrorCode::InvalidValue, "The wall thickness must be a number above zero.");
    }
    if (height_ && !detail::isPositive(*height_)) {
        return fail(ErrorCode::InvalidValue, "The wall height must be a number above zero.");
    }

    std::vector<std::unique_ptr<Command>> steps;
    std::vector<Id> newPoints;
    std::vector<Id> splitWalls;
    const auto run = [&](std::unique_ptr<Command> step) -> Status {
        const Status s = step->apply(project);
        if (s.ok()) steps.push_back(std::move(step));
        return s;
    };
    const auto makeEnd = [&](const WallEnd& end, Id& pointId) -> Status {
        switch (end.kind) {
        case WallEnd::Kind::Point:
            pointId = end.id;
            return {};
        case WallEnd::Kind::OnWall: {
            auto split = std::make_unique<SplitWallCommand>(end.id, end.offset);
            const SplitWallCommand* ref = split.get();
            if (const Status s = run(std::move(split)); !s.ok()) return s;
            pointId = ref->newPointId();
            newPoints.push_back(pointId);
            splitWalls.push_back(end.id);
            return {};
        }
        case WallEnd::Kind::NewPoint: {
            auto add = std::make_unique<AddPointCommand>(floorId_, end.position.x, end.position.y);
            const AddPointCommand* ref = add.get();
            if (const Status s = run(std::move(add)); !s.ok()) return s;
            pointId = ref->pointId();
            newPoints.push_back(pointId);
            return {};
        }
        }
        return fail(ErrorCode::InvalidValue, "Unknown wall end.");
    };

    Id fromId;
    Id toId;
    Id newWall;
    Status s = makeEnd(from_, fromId);
    if (s.ok()) s = makeEnd(to_, toId);
    if (s.ok()) {
        auto wallStep = std::make_unique<AddWallCommand>(fromId, toId, thickness, height_);
        const AddWallCommand* ref = wallStep.get();
        s = run(std::move(wallStep));
        if (s.ok()) newWall = ref->wallId();
    }
    std::vector<Id> newRooms;
    if (s.ok()) {
        auto roomStep = std::make_unique<SplitRoomsByWallCommand>(newWall);
        const SplitRoomsByWallCommand* ref = roomStep.get();
        s = run(std::move(roomStep));
        if (s.ok()) newRooms = ref->newRoomIds();
    }
    std::vector<Id> mergedWalls;
    std::vector<Id> mergedPoints;
    std::vector<std::unique_ptr<Command>> joins;
    if (s.ok() && mergeWalls_) {
        newWall = mergeAtEnds(project, *floor, newWall, fromId, from_.kind == WallEnd::Kind::Point, toId,
                              to_.kind == WallEnd::Kind::Point, joins, mergedWalls, mergedPoints);
    }
    if (!s.ok()) {
        for (std::size_t j = steps.size(); j-- > 0;) steps[j]->undo(project);
        return s;
    }
    for (std::unique_ptr<Command>& join : joins) steps.push_back(std::move(join));
    mergedWallIds_ = std::move(mergedWalls);
    mergedPointIds_ = std::move(mergedPoints);
    wallId_ = newWall;
    fromPointId_ = fromId;
    toPointId_ = toId;
    newPointIds_ = std::move(newPoints);
    splitWallIds_ = std::move(splitWalls);
    newRoomIds_ = std::move(newRooms);
    steps_ = std::move(steps);
    return {};
}

// Turns merging with straight walls at the ends on or off.
void DrawWallCommand::setMergeWalls(bool merge)
{
    mergeWalls_ = merge;
}

// The walls removed by merging in the last apply.
const std::vector<Id>& DrawWallCommand::mergedAwayWallIds() const
{
    return mergedWallIds_;
}

// The points removed by merging in the last apply.
const std::vector<Id>& DrawWallCommand::mergedAwayPointIds() const
{
    return mergedPointIds_;
}

// Undoes the steps in reverse order.
void DrawWallCommand::undo(Project& project)
{
    for (std::size_t i = steps_.size(); i-- > 0;) steps_[i]->undo(project);
}

unsigned DrawWallCommand::changes() const
{
    return Change::Points | Change::Walls | Change::Rooms | Change::Openings | Change::Items | Change::Lights;
}

Id DrawWallCommand::floorId() const
{
    return floorId_;
}

// Reads the thickness of the wall an end is on, or of the first wall that uses its point.
std::optional<double> joinedThickness(const Floor& floor, const WallEnd& end)
{
    switch (end.kind) {
    case WallEnd::Kind::OnWall:
        if (const Wall* w = findWall(floor, end.id)) return w->thickness;
        return std::nullopt;
    case WallEnd::Kind::Point:
        for (const Wall& w : floor.walls) {
            if (w.from == end.id || w.to == end.id) return w.thickness;
        }
        return std::nullopt;
    case WallEnd::Kind::NewPoint:
        return std::nullopt;
    }
    return std::nullopt;
}

JoinPointCommand::JoinPointCommand(Id pointId, WallEnd target, int mergeKey)
    : pointId_(std::move(pointId)), target_(std::move(target)), mergeKey_(mergeKey)
{
}

const Id& JoinPointCommand::pointId() const
{
    return pointId_;
}

// The point the walls now run to, empty until the first apply.
const Id& JoinPointCommand::targetPointId() const
{
    return targetPointId_;
}

int JoinPointCommand::mergeKey() const
{
    return mergeKey_;
}

void JoinPointCommand::setMergeWalls(bool merge)
{
    mergeWalls_ = merge;
}

// The wall that remains when two walls were merged by the last apply, empty when none were.
Id JoinPointCommand::mergedWallId() const
{
    return merge_ ? merge_->keptWallId() : Id();
}

// The rooms made by the room splits of the last apply.
std::vector<Id> JoinPointCommand::newRoomIds() const
{
    std::vector<Id> ids;
    for (const SplitRoomsByWallCommand& split : roomSplits_) {
        ids.insert(ids.end(), split.newRoomIds().begin(), split.newRoomIds().end());
    }
    return ids;
}

std::string JoinPointCommand::name() const
{
    return "Join point";
}

// Checks the target, splits a wall when the target is a place on one, moves the point's walls over with the
// joined thickness, removes the point and splits the rooms the moved walls cut. Any refusal puts the floor back.
Status JoinPointCommand::apply(Project& project)
{
    Floor* floor = detail::floorOfPoint(project.plan, pointId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no point " + pointId_ + ".");
    const auto elsewhere = [&](const Id& id) {
        const Floor* other = findFloorContaining(project.plan, id);
        return other && other != floor;
    };
    switch (target_.kind) {
    case WallEnd::Kind::NewPoint:
        return fail(ErrorCode::InvalidValue, "A point can only be joined to a point or a wall.");
    case WallEnd::Kind::Point:
        if (target_.id == pointId_) return fail(ErrorCode::InvalidValue, "A point cannot be joined to itself.");
        if (!findPoint(*floor, target_.id)) {
            if (elsewhere(target_.id)) return fail(ErrorCode::InvalidValue, "The point " + target_.id + " is on another floor.");
            return fail(ErrorCode::NotFound, "There is no point " + target_.id + ".");
        }
        break;
    case WallEnd::Kind::OnWall: {
        const Wall* w = findWall(*floor, target_.id);
        if (!w) {
            if (elsewhere(target_.id)) return fail(ErrorCode::InvalidValue, "The wall " + target_.id + " is on another floor.");
            return fail(ErrorCode::NotFound, "There is no wall " + target_.id + ".");
        }
        if (w->from == pointId_ || w->to == pointId_) {
            return fail(ErrorCode::InvalidValue, "A point cannot be joined to a wall that ends at it.");
        }
        break;
    }
    }

    previous_ = *floor;
    floorId_ = floor->id;
    const auto refuse = [&](Status status) {
        *floor = previous_;
        return status;
    };

    Id target = target_.id;
    if (target_.kind == WallEnd::Kind::OnWall) {
        if (!split_) split_.emplace(target_.id, target_.offset);
        if (const Status s = split_->apply(project); !s.ok()) return refuse(s);
        target = split_->newPointId();
    }
    const std::optional<double> thickness =
        joinedThickness(*floor, target_.kind == WallEnd::Kind::OnWall ? target_ : WallEnd::atPoint(target));
    const Vec2 targetAt = positionOf(*findPoint(*floor, target));

    std::vector<Id> moved;
    for (const Wall& w : floor->walls) {
        if (w.from != pointId_ && w.to != pointId_) continue;
        const Id& other = w.from == pointId_ ? w.to : w.from;
        if (other == target) {
            return refuse(fail(ErrorCode::InvalidValue, "The wall " + w.id + " already joins the two points."));
        }
        for (const Wall& v : floor->walls) {
            const bool same = (v.from == target && v.to == other) || (v.to == target && v.from == other);
            if (same) {
                return refuse(fail(ErrorCode::AlreadyExists,
                                   "The walls " + w.id + " and " + v.id + " would then join the same two points."));
            }
        }
        moved.push_back(w.id);
    }
    for (Wall& w : floor->walls) {
        if (w.from != pointId_ && w.to != pointId_) continue;
        const Point* other = findPoint(*floor, w.from == pointId_ ? w.to : w.from);
        if (!other) continue;
        const Vec2 from = w.from == pointId_ ? targetAt : positionOf(*other);
        const Vec2 to = w.to == pointId_ ? targetAt : positionOf(*other);
        if (thickness && detail::checkCurveLimits(from, to, w.bulge, *thickness, w.id).ok()) w.thickness = *thickness;
        if (const Status s = detail::checkCurveLimits(from, to, w.bulge, w.thickness, w.id); !s.ok()) return refuse(s);
        if (w.from == pointId_) w.from = target;
        if (w.to == pointId_) w.to = target;
    }
    std::erase_if(floor->points, [&](const Point& p) { return p.id == pointId_; });

    if (roomSplits_.empty()) {
        for (const Id& id : moved) roomSplits_.emplace_back(id);
    }
    for (SplitRoomsByWallCommand& split : roomSplits_) {
        if (const Status s = split.apply(project); !s.ok()) return refuse(s);
    }
    merge_.reset();
    if (mergeWalls_ && target_.kind == WallEnd::Kind::Point) {
        // Two walls left at the target, one of them moved there: try to make them one wall. The wall that was
        // already there is kept. A pair that cannot join stays as two walls.
        std::vector<Id> meeting;
        for (const Wall& w : floor->walls) {
            if (w.from == target || w.to == target) meeting.push_back(w.id);
        }
        const auto wasMoved = [&](const Id& id) { return std::find(moved.begin(), moved.end(), id) != moved.end(); };
        if (meeting.size() == 2 && (wasMoved(meeting[0]) || wasMoved(meeting[1]))) {
            const bool firstMoved = wasMoved(meeting[0]);
            JoinWallsCommand join(firstMoved ? meeting[1] : meeting[0], firstMoved ? meeting[0] : meeting[1]);
            if (join.apply(project).ok()) merge_ = std::move(join);
        }
    }
    targetPointId_ = target;
    return {};
}

// Puts the whole floor back as it was.
void JoinPointCommand::undo(Project& project)
{
    if (Floor* floor = findFloor(project.plan, floorId_)) *floor = previous_;
}

unsigned JoinPointCommand::changes() const
{
    return Change::Points | Change::Walls | Change::Rooms | Change::Openings | Change::Items | Change::Lights |
           Change::Outdoor;
}

Id JoinPointCommand::floorId() const
{
    return floorId_;
}

}

namespace plynth {

SetWallBulgeCommand::SetWallBulgeCommand(Id wallId, double bulge, int mergeKey)
    : wallId_(std::move(wallId)), bulge_(bulge), mergeKey_(mergeKey)
{
}

std::string SetWallBulgeCommand::name() const
{
    return "Bend wall";
}

// Sets the bulge after checking it gives a real arc, remembering the old one.
Status SetWallBulgeCommand::apply(Project& project)
{
    Floor* floor = detail::floorOfWall(project.plan, wallId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no wall " + wallId_ + ".");
    Wall* wall = findWall(*floor, wallId_);
    if (!std::isfinite(bulge_)) return fail(ErrorCode::InvalidValue, "The bend must be a finite number.");
    const WallCurve straight = wallCurve(*floor, *wall);
    if (!straight.valid) return fail(ErrorCode::NotFound, "The wall " + wallId_ + " has a missing point.");
    const double size = std::fabs(bulge_);
    const double stored = size < kMinBulge ? 0.0 : bulge_;
    if (stored != 0.0) {
        const double limit = kMaxBulgeRatio * straight.chord;
        if (size > limit + 1e-9) {
            char text[32];
            std::snprintf(text, sizeof text, "%.2f", limit);
            return fail(ErrorCode::InvalidValue,
                        std::string("The bend is too large for this wall. The most is a half circle, a bend of ") + text + " m.");
        }
        const double radius = (straight.chord * straight.chord / 4.0 + size * size) / (2.0 * size);
        if (!(radius > wall->thickness / 2.0)) {
            return fail(ErrorCode::InvalidValue, "The bend is too tight for the thickness of this wall.");
        }
    }
    floorId_ = floor->id;
    previous_ = wall->bulge;
    wall->bulge = stored;
    return {};
}

// Puts the old bulge back.
void SetWallBulgeCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    if (Wall* wall = findWall(*floor, wallId_)) wall->bulge = previous_;
}

unsigned SetWallBulgeCommand::changes() const
{
    return Change::Walls;
}

Id SetWallBulgeCommand::floorId() const
{
    return floorId_;
}

// Takes over the later bulge of the same wall in the same drag.
bool SetWallBulgeCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetWallBulgeCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->wallId_ != wallId_) return false;
    bulge_ = other->bulge_;
    return true;
}

}

namespace plynth {

SetWallKindCommand::SetWallKindCommand(Id wallId, WallKind kind, std::optional<double> beam, std::optional<CurtainGrid> curtain,
                                       std::optional<LogWall> log)
    : wallId_(std::move(wallId)), kind_(kind), beam_(beam), curtain_(std::move(curtain)), log_(std::move(log))
{
}

std::string SetWallKindCommand::name() const
{
    return "Set wall kind";
}

// Sets the kind, beam, curtain grid and log settings of the wall unless they are refused.
Status SetWallKindCommand::apply(Project& project)
{
    Floor* floor = detail::floorOfWall(project.plan, wallId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no wall " + wallId_ + ".");
    Wall* wall = findWall(*floor, wallId_);
    Wall changed = *wall;
    changed.kind = kind_;
    changed.beam = beam_;
    if (const Status s = checkOpenWall(changed, *floor); !s.ok()) return s;
    if (curtain_) {
        if (kind_ != WallKind::Curtain) return fail(ErrorCode::InvalidValue, "A curtain grid can only be set on a curtain wall.");
        if (const Status s = checkCurtainGrid(*curtain_, std::string()); !s.ok()) return s;
        if (curtain_->mullionAsset) {
            if (const Status s = checkPartAssetValues(*curtain_->mullionAsset, std::string()); !s.ok()) return s;
        }
        if (curtain_->panelAsset) {
            if (const Status s = checkPartAssetValues(*curtain_->panelAsset, std::string()); !s.ok()) return s;
        }
    }
    if (log_) {
        if (kind_ != WallKind::Log) return fail(ErrorCode::InvalidValue, "Log settings can only be set on a log wall.");
        if (const Status s = checkLogWallValues(*log_, std::string()); !s.ok()) return s;
        if (log_->cornerAsset) {
            if (const Status s = checkPartAssetValues(*log_->cornerAsset, std::string()); !s.ok()) return s;
        }
    }
    floorId_ = floor->id;
    previousKind_ = wall->kind;
    previousBeam_ = wall->beam;
    previousCurtain_ = wall->curtain;
    previousLog_ = wall->log;
    previousThickness_ = wall->thickness;
    wall->kind = kind_;
    wall->beam = beam_;
    wall->curtain = kind_ == WallKind::Curtain ? std::optional<CurtainGrid>(curtain_.value_or(CurtainGrid{})) : std::nullopt;
    wall->log = kind_ == WallKind::Log ? std::optional<LogWall>(log_.value_or(LogWall{})) : std::nullopt;
    if (wall->log) wall->thickness = wall->log->size;
    return {};
}

// Puts the old kind and beam back.
void SetWallKindCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    if (Wall* wall = findWall(*floor, wallId_)) {
        wall->kind = previousKind_;
        wall->beam = previousBeam_;
        wall->curtain = previousCurtain_;
        wall->log = previousLog_;
        wall->thickness = previousThickness_;
    }
}

unsigned SetWallKindCommand::changes() const
{
    return Change::Walls;
}

Id SetWallKindCommand::floorId() const
{
    return floorId_;
}

SetWallHeightCommand::SetWallHeightCommand(Id wallId, std::optional<double> height, int mergeKey)
    : wallId_(std::move(wallId)), height_(height), mergeKey_(mergeKey)
{
}

std::string SetWallHeightCommand::name() const
{
    return height_ ? "Set wall height" : "Clear wall height";
}

// Sets or clears the wall's own height unless an opening on the wall would end up above it.
Status SetWallHeightCommand::apply(Project& project)
{
    Floor* floor = detail::floorOfWall(project.plan, wallId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no wall " + wallId_ + ".");
    if (height_ && !detail::isPositive(*height_)) {
        return fail(ErrorCode::InvalidValue, "The wall height must be a number above zero.");
    }
    Wall* wall = findWall(*floor, wallId_);
    const double top = height_ ? *height_ : floor->ceilingHeight;
    for (const Opening& o : floor->openings) {
        if (o.wall != wallId_) continue;
        if (o.sill + o.height > top + kOpeningTouchTolerance) {
            char text[48];
            std::snprintf(text, sizeof text, "%.2f m", top);
            return fail(ErrorCode::InvalidValue,
                        "The opening " + o.id + " would reach above the wall, which would be " + text + " high.");
        }
    }
    floorId_ = floor->id;
    previous_ = wall->height;
    wall->height = height_;
    return {};
}

// Puts the old height back.
void SetWallHeightCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    if (Wall* wall = findWall(*floor, wallId_)) wall->height = previous_;
}

unsigned SetWallHeightCommand::changes() const
{
    return Change::Walls;
}

Id SetWallHeightCommand::floorId() const
{
    return floorId_;
}

// Takes over the later height of the same wall in the same series of changes.
bool SetWallHeightCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetWallHeightCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->wallId_ != wallId_) return false;
    height_ = other->height_;
    return true;
}

}

namespace plynth {

namespace {

// What a join of two walls needs, worked out once by planJoin.
struct JoinPlan {
    const Wall* keep = nullptr;
    const Wall* drop = nullptr;
    Id joint;             // the shared point
    Id outer;             // the far end of the dropped wall, which becomes an end of the merged wall
    double keepLength = 0.0;
    double dropLength = 0.0;
    bool keepFirst = true;     // the kept wall runs into the joint, so it is the first part of the merged wall
    bool dropReversed = false; // the dropped wall runs against the merged wall's direction
};

// The text of an optional material for a message.
std::string materialText(const std::optional<std::string>& material)
{
    return material ? "\"" + *material + "\"" : std::string("none");
}

// Checks that two walls of a floor can be joined and works out how.
Status planJoin(const Floor& floor, const Id& aId, const Id& bId, JoinPlan& out)
{
    if (aId == bId) return fail(ErrorCode::InvalidValue, "A wall cannot be joined to itself.");
    const Wall* a = findWall(floor, aId);
    if (!a) return fail(ErrorCode::NotFound, "There is no wall " + aId + ".");
    const Wall* b = findWall(floor, bId);
    if (!b) return fail(ErrorCode::NotFound, "There is no wall " + bId + ".");

    const std::string both = "The walls " + aId + " and " + bId;
    std::vector<Id> shared;
    for (const Id& pa : {a->from, a->to}) {
        for (const Id& pb : {b->from, b->to}) {
            if (pa == pb) shared.push_back(pa);
        }
    }
    if (shared.empty()) return fail(ErrorCode::InvalidValue, both + " do not meet end to end.");
    if (shared.size() > 1) return fail(ErrorCode::InvalidValue, both + " join the same two points.");
    const Id joint = shared.front();
    for (const Wall& w : floor.walls) {
        if (w.id == aId || w.id == bId) continue;
        if (w.from == joint || w.to == joint) {
            return fail(ErrorCode::InvalidValue, "The wall " + w.id + " also ends where " + aId + " and " + bId +
                                                     " meet, so they cannot be joined.");
        }
    }

    const WallCurve curveA = wallCurve(floor, *a);
    const WallCurve curveB = wallCurve(floor, *b);
    if (!curveA.valid) return fail(ErrorCode::NotFound, "The wall " + aId + " has a missing point.");
    if (!curveB.valid) return fail(ErrorCode::NotFound, "The wall " + bId + " has a missing point.");
    if (curveA.curved || curveB.curved) {
        return fail(ErrorCode::InvalidValue, "Only straight walls can be joined. " + (curveA.curved ? aId : bId) +
                                                 " is curved.");
    }
    if (std::fabs(a->thickness - b->thickness) > 1e-6) {
        return fail(ErrorCode::InvalidValue, both + " have different thicknesses, so they cannot be joined.");
    }
    if (a->height.has_value() != b->height.has_value() ||
        (a->height && std::fabs(*a->height - *b->height) > 1e-6)) {
        return fail(ErrorCode::InvalidValue, both + " have different heights, so they cannot be joined.");
    }
    if (a->materialInside != b->materialInside) {
        return fail(ErrorCode::InvalidValue, both + " have different inside materials (" + materialText(a->materialInside) +
                                                 " and " + materialText(b->materialInside) +
                                                 "). Give them the same material first.");
    }
    if (a->materialOutside != b->materialOutside) {
        return fail(ErrorCode::InvalidValue, both + " have different outside materials (" + materialText(a->materialOutside) +
                                                 " and " + materialText(b->materialOutside) +
                                                 "). Give them the same material first.");
    }

    // The kept wall is a; it is the first part of the merged wall when it runs into the joint.
    const bool keepFirst = a->to == joint;
    const Id outerA = a->from == joint ? a->to : a->from;
    const Id outer = b->from == joint ? b->to : b->from;
    if (outerA == outer) return fail(ErrorCode::InvalidValue, both + " form a loop, so they cannot be joined.");
    for (const Wall& w : floor.walls) {
        if (w.id == aId || w.id == bId) continue;
        if ((w.from == outerA && w.to == outer) || (w.from == outer && w.to == outerA)) {
            return fail(ErrorCode::AlreadyExists,
                        "The wall " + w.id + " already joins the far ends of " + aId + " and " + bId + ".");
        }
    }

    const Vec2 pa = positionOf(*findPoint(floor, outerA));
    const Vec2 pj = positionOf(*findPoint(floor, joint));
    const Vec2 pb = positionOf(*findPoint(floor, outer));
    const Vec2 u{pj.x - pa.x, pj.y - pa.y};
    const Vec2 v{pb.x - pj.x, pb.y - pj.y};
    const double cross = u.x * v.y - u.y * v.x;
    const double dot = u.x * v.x + u.y * v.y;
    const double angle = std::atan2(std::fabs(cross), dot);
    if (!(angle <= kJoinWallsAngle)) {
        char text[32];
        std::snprintf(text, sizeof text, "%.1f", angle * 180.0 / 3.14159265358979323846);
        return fail(ErrorCode::InvalidValue, both + " are not in a straight line (they turn by " + text +
                                                 " degrees), so they cannot be joined.");
    }

    out.keep = a;
    out.drop = b;
    out.joint = joint;
    out.outer = outer;
    out.keepLength = curveA.length;
    out.dropLength = curveB.length;
    out.keepFirst = keepFirst;
    out.dropReversed = keepFirst ? b->to == joint : b->from == joint;
    return {};
}

WallSide flipped(WallSide side)
{
    return side == WallSide::Left ? WallSide::Right : WallSide::Left;
}

}

Status checkJoinWalls(const Floor& floor, const Id& wallId, const Id& otherWallId)
{
    JoinPlan plan;
    return planJoin(floor, wallId, otherWallId, plan);
}

JoinWallsCommand::JoinWallsCommand(Id wallId, Id otherWallId)
    : wallId_(std::move(wallId)), otherWallId_(std::move(otherWallId))
{
}

// The wall that remains, empty until the first apply.
const Id& JoinWallsCommand::keptWallId() const
{
    return floorId_.empty() ? floorId_ : wallId_;
}

// The wall that was removed, empty until the first apply.
const Id& JoinWallsCommand::removedWallId() const
{
    return floorId_.empty() ? floorId_ : otherWallId_;
}

// The point that was removed, empty until the first apply.
const Id& JoinWallsCommand::removedPointId() const
{
    return removedPointId_;
}

std::string JoinWallsCommand::name() const
{
    return "Join walls";
}

// Merges the second wall into the first: moves its openings, items, screens and cladding over with their
// offsets moved along, fixes the rooms, then removes the second wall and the shared point.
Status JoinWallsCommand::apply(Project& project)
{
    Floor* floor = detail::floorOfWall(project.plan, wallId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no wall " + wallId_ + ".");
    if (!findWall(*floor, otherWallId_)) {
        if (findFloorContaining(project.plan, otherWallId_)) {
            return fail(ErrorCode::InvalidValue,
                        "The walls " + wallId_ + " and " + otherWallId_ + " are on different floors.");
        }
        return fail(ErrorCode::NotFound, "There is no wall " + otherWallId_ + ".");
    }
    JoinPlan plan;
    if (const Status s = planJoin(*floor, wallId_, otherWallId_, plan); !s.ok()) return s;

    previous_ = *floor;
    floorId_ = floor->id;
    removedPointId_ = plan.joint;

    const double keepShift = plan.keepFirst ? 0.0 : plan.dropLength;
    const double dropBase = plan.keepFirst ? plan.keepLength : 0.0;
    const double dropLength = plan.dropLength;
    const bool reversed = plan.dropReversed;
    const auto mapDrop = [&](double offset) { return dropBase + (reversed ? dropLength - offset : offset); };

    for (Opening& o : floor->openings) {
        if (o.wall == wallId_) {
            o.offset += keepShift;
        } else if (o.wall == otherWallId_) {
            o.wall = wallId_;
            o.offset = mapDrop(o.offset);
            if (reversed) {
                o.hinge = o.hinge == HingeEnd::Start ? HingeEnd::End : HingeEnd::Start;
                o.swing = flipped(o.swing);
                if (o.depth) o.depth = -*o.depth;
            }
        }
    }
    for (Item& item : floor->items) {
        if (item.wall == otherWallId_) item.wall = wallId_;
    }
    for (Awning& a : floor->awnings) {
        if (a.wall == wallId_) {
            if (!plan.keepFirst) a.start = a.start.value_or(0.0) + keepShift;
            a.end = a.end ? *a.end + keepShift : keepShift + plan.keepLength;
        } else if (a.wall == otherWallId_) {
            const double start = a.start.value_or(0.0);
            const double end = a.end.value_or(dropLength);
            a.wall = wallId_;
            if (reversed) {
                a.start = mapDrop(end);
                a.end = mapDrop(start);
                a.side = flipped(a.side);
            } else {
                a.start = mapDrop(start);
                a.end = mapDrop(end);
            }
        }
    }
    for (SlatScreen& s : floor->slatScreens) {
        if (s.wall == wallId_) {
            if (!plan.keepFirst) s.start = s.start.value_or(0.0) + keepShift;
            s.end = s.end ? *s.end + keepShift : keepShift + plan.keepLength;
        } else if (s.wall == otherWallId_) {
            const double start = s.start.value_or(0.0);
            const double end = s.end.value_or(dropLength);
            s.wall = wallId_;
            if (reversed) {
                s.start = mapDrop(end);
                s.end = mapDrop(start);
                s.side = flipped(s.side);
            } else {
                s.start = mapDrop(start);
                s.end = mapDrop(end);
            }
        }
    }
    for (Room& r : floor->rooms) {
        const auto dropped = std::find(r.walls.begin(), r.walls.end(), otherWallId_);
        if (dropped == r.walls.end()) continue;
        if (std::find(r.walls.begin(), r.walls.end(), wallId_) == r.walls.end()) {
            *dropped = wallId_;
        } else {
            r.walls.erase(dropped);
        }
    }

    Wall* keep = findWall(*floor, wallId_);
    const Wall* drop = findWall(*floor, otherWallId_);
    std::vector<CladdingZone> zones;
    for (CladdingZone z : keep->cladding) {
        z.start += keepShift;
        z.end += keepShift;
        zones.push_back(std::move(z));
    }
    for (CladdingZone z : drop->cladding) {
        const double start = z.start;
        const double end = z.end;
        if (reversed) {
            z.start = mapDrop(end);
            z.end = mapDrop(start);
            z.side = flipped(z.side);
        } else {
            z.start = mapDrop(start);
            z.end = mapDrop(end);
        }
        zones.push_back(std::move(z));
    }
    keep->cladding = std::move(zones);
    if (plan.keepFirst) {
        keep->to = plan.outer;
    } else {
        keep->from = plan.outer;
    }
    std::erase_if(floor->walls, [&](const Wall& w) { return w.id == otherWallId_; });
    std::erase_if(floor->points, [&](const Point& p) { return p.id == plan.joint; });
    return {};
}

// Puts the whole floor back as it was.
void JoinWallsCommand::undo(Project& project)
{
    if (Floor* floor = findFloor(project.plan, floorId_)) *floor = previous_;
}

unsigned JoinWallsCommand::changes() const
{
    return Change::Points | Change::Walls | Change::Rooms | Change::Openings | Change::Items | Change::Outdoor;
}

Id JoinWallsCommand::floorId() const
{
    return floorId_;
}

}

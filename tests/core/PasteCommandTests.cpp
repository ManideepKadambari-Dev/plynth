#include "ObjectFixtures.h"

#include <plynth/core/commands/ClipboardCommands.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;

namespace {

PlanClip clipOf(const Plan& plan, const std::vector<Id>& ids)
{
    ClipBuild build = copyObjects(plan, ids);
    requireOk(build.status);
    return build.clip;
}

// Every id the plan holds on a floor and in its site, to tell new objects from old ones.
std::set<Id> idsBefore(const Plan& plan)
{
    std::set<Id> ids;
    for (const Floor& f : plan.floors) {
        for (const Point& p : f.points) ids.insert(p.id);
        for (const Wall& w : f.walls) ids.insert(w.id);
        for (const Room& r : f.rooms) ids.insert(r.id);
        for (const Opening& o : f.openings) ids.insert(o.id);
        for (const Item& i : f.items) ids.insert(i.id);
        for (const LightMarker& l : f.lights) ids.insert(l.id);
    }
    for (const SiteBoundary& b : plan.site.boundaries) {
        ids.insert(b.id);
        for (const Gate& g : b.gates) ids.insert(g.id);
    }
    for (const SiteSurface& s : plan.site.surfaces) ids.insert(s.id);
    return ids;
}

bool closeTo(double a, double b)
{
    return std::fabs(a - b) < 1e-6;
}

}

TEST_CASE("paste gives every object a new id and keeps the originals", "[core][paste]") {
    Project p = objectsProject();
    const Project before = p;
    const std::set<Id> oldIds = idsBefore(p.plan);
    PasteObjectsCommand paste(clipOf(p.plan, {"r1", "i1", "i2"}), "f1", {0.5, 0.5});
    REQUIRE(paste.name() == "Paste");
    requireOk(paste.apply(p));
    requirePlanValid(p.plan);

    REQUIRE(paste.skipped().empty());
    REQUIRE(paste.pasted().size() == 11);
    for (const ObjectRef& made : paste.pasted()) {
        INFO(made.id);
        REQUIRE(oldIds.count(made.id) == 0);
        REQUIRE(made.floor == "f1");
    }
    const Floor& f = p.plan.floors[0];
    REQUIRE(f.points.size() == before.plan.floors[0].points.size() + 4);
    REQUIRE(f.walls.size() == 7 + 4);
    REQUIRE(f.rooms.size() == 3);
    REQUIRE(f.items.size() == 4);
    // The originals are as they were.
    REQUIRE(*findItem(f, "i1") == *findItem(before.plan.floors[0], "i1"));
    REQUIRE(*findWall(f, "w1") == *findWall(before.plan.floors[0], "w1"));
}

TEST_CASE("paste follows references to the new ids and moves by the offset", "[core][paste]") {
    Project p = objectsProject();
    PasteObjectsCommand paste(clipOf(p.plan, {"r1", "i1", "i2"}), "f1", {0.5, 0.5});
    requireOk(paste.apply(p));
    const Floor& f = p.plan.floors[0];

    const ObjectRef* newRoom = nullptr;
    const ObjectRef* newChair = nullptr;
    const ObjectRef* newLamp = nullptr;
    for (const ObjectRef& made : paste.pasted()) {
        if (made.kind == ObjectKind::Room) newRoom = &made;
        if (made.kind == ObjectKind::Item && !newChair) newChair = &made;
        else if (made.kind == ObjectKind::Item) newLamp = &made;
    }
    REQUIRE(newRoom);
    REQUIRE(newChair);
    REQUIRE(newLamp);
    const Room* room = findRoom(f, newRoom->id);
    REQUIRE(room);
    REQUIRE(room->walls.size() == 4);
    for (const Id& wallId : room->walls) {
        const Wall* w = findWall(f, wallId);
        REQUIRE(w);
        REQUIRE(findPoint(f, w->from));
        REQUIRE(findPoint(f, w->to));
        REQUIRE(w->id != "w1");
    }
    const Item* chair = findItem(f, newChair->id);
    const Item* lamp = findItem(f, newLamp->id);
    REQUIRE(chair);
    REQUIRE(lamp);
    REQUIRE(closeTo(chair->x, 2.0));
    REQUIRE(closeTo(chair->y, 2.5));
    REQUIRE(lamp->on == std::optional<Id>(chair->id));
    REQUIRE(closeTo(lamp->z, 0.9));
    REQUIRE(chair->room.has_value());

    // The corner p1 of the copied room is 0.5 m along and down.
    bool corner = false;
    for (const Point& pt : f.points) {
        if (closeTo(pt.x, 0.5) && closeTo(pt.y, 0.5)) corner = true;
    }
    REQUIRE(corner);
}

TEST_CASE("undo restores the project exactly and redo gives the same ids", "[core][paste]") {
    Project p = objectsProject();
    const Project before = p;
    PasteObjectsCommand paste(clipOf(p.plan, {"r1", "i1", "i2", "ss1", "o1"}), "f1", {0.5, 0.5});
    requireOk(paste.apply(p));
    const Project after = p;
    const std::vector<ObjectRef> first = paste.pasted();
    REQUIRE(after != before);

    paste.undo(p);
    REQUIRE(p == before);
    requireOk(paste.apply(p));
    REQUIRE(p == after);
    REQUIRE(paste.pasted() == first);
}

TEST_CASE("an opening on a wall that was not copied slides along it and is kept on the same floor", "[core][paste]") {
    Project p = objectsProject();
    PasteObjectsCommand paste(clipOf(p.plan, {"o1"}), "f1", {0.5, 0.5});
    requireOk(paste.apply(p));
    requirePlanValid(p.plan);
    REQUIRE(paste.skipped().empty());
    REQUIRE(paste.pasted().size() == 1);
    const Floor& f = p.plan.floors[0];
    REQUIRE(f.openings.size() == 2);
    const Opening* copy = findOpening(f, paste.pasted()[0].id);
    REQUIRE(copy);
    REQUIRE(copy->wall == "w1");
    REQUIRE(copy->id != "o1");
    REQUIRE(closeTo(copy->offset, 2.0));
    REQUIRE(f.walls.size() == 7);
}

TEST_CASE("an opening is left out on a floor that lacks its wall", "[core][paste]") {
    Project p = objectsProject();
    addSecondFloor(p);
    const Project before = p;

    PasteObjectsCommand alone(clipOf(p.plan, {"o1"}), "f2", {0.0, 0.0});
    const Status refused = alone.apply(p);
    REQUIRE(refused.code == ErrorCode::InvalidValue);
    REQUIRE(p == before);

    PasteObjectsCommand mixed(clipOf(p.plan, {"o1", "i1"}), "f2", {0.0, 0.0});
    requireOk(mixed.apply(p));
    requirePlanValid(p.plan);
    REQUIRE(mixed.pasted().size() == 1);
    REQUIRE(mixed.pasted()[0].kind == ObjectKind::Item);
    REQUIRE(mixed.pasted()[0].floor == "f2");
    REQUIRE(mixed.skipped().size() == 1);
    REQUIRE(mixed.skipped()[0].find("Door") != std::string::npos);
    const Floor& upstairs = p.plan.floors[1];
    REQUIRE(upstairs.items.size() == 1);
    REQUIRE(closeTo(upstairs.items[0].x, 1.5));
    REQUIRE(upstairs.openings.empty());
    mixed.undo(p);
    REQUIRE(p == before);
}

TEST_CASE("site objects are pasted on the ground level floor only", "[core][paste]") {
    Project p = objectsProject();
    addSecondFloor(p);
    const Project before = p;

    PasteObjectsCommand upstairs(clipOf(p.plan, {"ss1", "sb1"}), "f2", {0.0, 0.0});
    REQUIRE(upstairs.apply(p).code == ErrorCode::InvalidValue);
    REQUIRE(p == before);

    PasteObjectsCommand mixed(clipOf(p.plan, {"ss1", "i1"}), "f2", {0.0, 0.0});
    requireOk(mixed.apply(p));
    REQUIRE(mixed.skipped().size() == 1);
    REQUIRE(p.plan.site.surfaces.size() == 1);
    mixed.undo(p);
    REQUIRE(p == before);

    PasteObjectsCommand ground(clipOf(p.plan, {"ss1", "sb1"}), "f1", {1.0, 0.0});
    requireOk(ground.apply(p));
    requirePlanValid(p.plan);
    REQUIRE(p.plan.site.surfaces.size() == 2);
    REQUIRE(p.plan.site.boundaries.size() == 2);
    const SiteBoundary& fence = p.plan.site.boundaries[1];
    REQUIRE(fence.id != "sb1");
    REQUIRE(fence.gates.size() == 1);
    REQUIRE(fence.gates[0].id != "g1");
    REQUIRE(closeTo(fence.points[0].x, 1.0));
    const SiteSurface& lawn = p.plan.site.surfaces[1];
    REQUIRE(lawn.id != "ss1");
    REQUIRE(closeTo(lawn.outline[0].x, 2.0));
}

TEST_CASE("a clip pastes into another project", "[core][paste]") {
    Project source = objectsProject();
    const PlanClip clip = clipOf(source.plan, {"r1", "i1"});
    Project target = makeNewProject();
    PasteObjectsCommand paste(clip, "f1", {0.0, 0.0});
    requireOk(paste.apply(target));
    requirePlanValid(target.plan);
    const Floor& f = target.plan.floors[0];
    REQUIRE(f.walls.size() == 4);
    REQUIRE(f.items.size() == 1);
    REQUIRE(f.rooms.size() == 1);
    REQUIRE(f.items[0].room == std::optional<Id>(f.rooms[0].id));
}

TEST_CASE("paste refuses an unknown floor and a bad offset", "[core][paste]") {
    Project p = objectsProject();
    const Project before = p;
    PasteObjectsCommand nowhere(clipOf(p.plan, {"i1"}), "f9", {0.0, 0.0});
    REQUIRE(nowhere.apply(p).code == ErrorCode::NotFound);
    PasteObjectsCommand bad(clipOf(p.plan, {"i1"}), "f1", {std::nan(""), 0.0});
    REQUIRE(bad.apply(p).code == ErrorCode::InvalidValue);
    REQUIRE(p == before);
}

TEST_CASE("duplicate copies on the same floor, moved by half a metre", "[core][paste]") {
    Project p = objectsProject();
    const Project before = p;
    DuplicateBuild build = makeDuplicateCommand(p.plan, std::vector<Id>{"i1", "i2"});
    requireOk(build.status);
    REQUIRE(build.command);
    REQUIRE(build.command->name() == "Duplicate");
    requireOk(build.command->apply(p));
    requirePlanValid(p.plan);
    const Floor& f = p.plan.floors[0];
    REQUIRE(f.items.size() == 4);
    REQUIRE(closeTo(f.items[2].x, 2.0));
    REQUIRE(closeTo(f.items[2].y, 2.5));
    REQUIRE(f.items[3].on == std::optional<Id>(f.items[2].id));
    build.command->undo(p);
    REQUIRE(p == before);

    const DuplicateBuild none = makeDuplicateCommand(p.plan, std::vector<Id>{"nothing"});
    REQUIRE(none.status.code == ErrorCode::NotFound);
    REQUIRE_FALSE(none.command);
}

#include "ObjectFixtures.h"

#include <plynth/core/commands/MoveObjectsCommands.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using namespace plynth;
using namespace plynth::test;

namespace {

bool closeTo(double a, double b)
{
    return std::fabs(a - b) < 1e-6;
}

// Builds the move, runs it, checks the plan is valid, then undoes and redoes it.
void runMove(Project& p, const std::vector<Id>& ids, Vec2 offset)
{
    const Project before = p;
    MoveBuild build = makeMoveCommand(p.plan, ids, offset);
    requireOk(build.status);
    REQUIRE(build.command);
    REQUIRE(build.command->name() == "Move");
    REQUIRE(p == before);
    requireOk(build.command->apply(p));
    requirePlanValid(p.plan);
    const Project after = p;
    build.command->undo(p);
    REQUIRE(p == before);
    requireOk(build.command->apply(p));
    REQUIRE(p == after);
}

// A wall item on w1 at the given offset along it.
void addWallItem(Project& p, double offset)
{
    Floor& f = p.plan.floors[0];
    Item tv;
    tv.id = "i7";
    tv.asset = "tv";
    tv.size = {0.8, 0.05, 0.5};
    tv.z = 1.2;
    const ItemPose pose = wallItemPose(f, *findWall(f, "w1"), WallSide::Right, offset, tv.size);
    requireOk(pose.status);
    tv.x = pose.position.x;
    tv.y = pose.position.y;
    tv.rotation = pose.rotation;
    tv.wall = "w1";
    f.items.push_back(tv);
}

}

TEST_CASE("a wall moves its points and the walls on them follow", "[core][move]") {
    Project p = objectsProject();
    const MoveBuild build = makeMoveCommand(p.plan, std::vector<Id>{"w1"}, {0.0, -1.0});
    requireOk(build.status);
    REQUIRE(build.moved == std::vector<ObjectRef>{ref(ObjectKind::Wall, "w1")});
    REQUIRE(build.command->floorId() == "f1");
    REQUIRE(build.command->changes() != 0);

    runMove(p, {"w1"}, {0.0, -1.0});
    const Floor& f = p.plan.floors[0];
    REQUIRE(closeTo(findPoint(f, "p1")->y, -1.0));
    REQUIRE(closeTo(findPoint(f, "p5")->y, -1.0));
    REQUIRE(closeTo(findPoint(f, "p2")->y, 0.0));
    REQUIRE(closeTo(findPoint(f, "p4")->y, 4.0));
    // The door stays where it is on its wall.
    REQUIRE(closeTo(findOpening(f, "o1")->offset, 1.5));
}

TEST_CASE("a point shared by two listed walls moves once", "[core][move]") {
    Project p = objectsProject();
    runMove(p, {"w1", "w2"}, {0.0, -1.0});
    const Floor& f = p.plan.floors[0];
    REQUIRE(closeTo(findPoint(f, "p1")->y, -1.0));
    REQUIRE(closeTo(findPoint(f, "p5")->y, -1.0));
    REQUIRE(closeTo(findPoint(f, "p2")->y, -1.0));
    REQUIRE(closeTo(findPoint(f, "p3")->y, 4.0));
}

TEST_CASE("a room moves the points of its walls", "[core][move]") {
    Project p = objectsProject();
    runMove(p, {"r1"}, {10.0, 0.0});
    const Floor& f = p.plan.floors[0];
    REQUIRE(closeTo(findPoint(f, "p1")->x, 10.0));
    REQUIRE(closeTo(findPoint(f, "p4")->x, 10.0));
    REQUIRE(closeTo(findPoint(f, "p5")->x, 13.0));
    REQUIRE(closeTo(findPoint(f, "p2")->x, 6.0));
}

TEST_CASE("an opening slides along its wall when the wall stays", "[core][move]") {
    Project p = objectsProject();
    runMove(p, {"o1"}, {0.5, 0.3});
    REQUIRE(closeTo(findOpening(p.plan.floors[0], "o1")->offset, 2.0));
}

TEST_CASE("an opening stays on its wall however far it is moved", "[core][move]") {
    Project p = objectsProject();
    runMove(p, {"o1"}, {5.0, 0.0});
    const Opening* o = findOpening(p.plan.floors[0], "o1");
    REQUIRE(o->offset > 1.5);
    REQUIRE(o->offset + o->width / 2.0 <= 2.85 + 1e-6);
}

TEST_CASE("an opening moved with its wall keeps its place on it", "[core][move]") {
    Project p = objectsProject();
    runMove(p, {"w1", "o1"}, {0.0, -1.0});
    const Floor& f = p.plan.floors[0];
    REQUIRE(closeTo(findOpening(f, "o1")->offset, 1.5));
    REQUIRE(closeTo(findPoint(f, "p1")->y, -1.0));
}

TEST_CASE("an item moves the items that stand on it", "[core][move]") {
    Project p = objectsProject();
    runMove(p, {"i1"}, {1.0, 0.0});
    const Floor& f = p.plan.floors[0];
    REQUIRE(closeTo(findItem(f, "i1")->x, 2.5));
    REQUIRE(closeTo(findItem(f, "i2")->x, 2.5));
    REQUIRE(closeTo(findItem(f, "i2")->z, 0.9));
    REQUIRE(findItem(f, "i2")->on == std::optional<Id>("i1"));
}

TEST_CASE("items moved into another room take that room", "[core][move]") {
    Project p = objectsProject();
    runMove(p, {"i1"}, {3.0, 0.0});
    const Floor& f = p.plan.floors[0];
    REQUIRE(findItem(f, "i1")->room == std::optional<Id>("r2"));
    REQUIRE(findItem(f, "i2")->room == std::optional<Id>("r2"));
}

TEST_CASE("an item moved off the item it stood on goes back on the floor", "[core][move]") {
    Project p = objectsProject();
    runMove(p, {"i2"}, {2.0, 0.0});
    const Item* lamp = findItem(p.plan.floors[0], "i2");
    REQUIRE_FALSE(lamp->on.has_value());
    REQUIRE(closeTo(lamp->z, 0.0));
    REQUIRE(closeTo(lamp->x, 3.5));

    Project q = objectsProject();
    runMove(q, {"i2"}, {0.1, 0.0});
    const Item* still = findItem(q.plan.floors[0], "i2");
    REQUIRE(still->on == std::optional<Id>("i1"));
    REQUIRE(closeTo(still->z, 0.9));
}

TEST_CASE("a light and a ceiling object move by the offset", "[core][move]") {
    Project p = objectsProject();
    runMove(p, {"l1"}, {-1.0, 1.0});
    const LightMarker* light = findLight(p.plan.floors[0], "l1");
    REQUIRE(closeTo(light->x, 3.5));
    REQUIRE(closeTo(light->y, 3.0));
    REQUIRE(light->room == std::optional<Id>("r2"));
}

TEST_CASE("site objects move and a gate slides along its fence", "[core][move]") {
    Project p = objectsProject();
    runMove(p, {"ss1"}, {1.0, 0.0});
    REQUIRE(closeTo(p.plan.site.surfaces[0].outline[0].x, 2.0));

    Project q = objectsProject();
    MoveBuild site = makeMoveCommand(q.plan, std::vector<Id>{"ss1"}, {1.0, 0.0});
    requireOk(site.status);
    REQUIRE(site.command->floorId() == "f1");

    runMove(q, {"g1"}, {1.0, 0.5});
    REQUIRE(closeTo(q.plan.site.boundaries[0].gates[0].offset, 6.0));
    REQUIRE(closeTo(q.plan.site.boundaries[0].points[0].x, 0.0));

    Project r = objectsProject();
    runMove(r, {"sb1"}, {0.0, 1.0});
    REQUIRE(closeTo(r.plan.site.boundaries[0].points[0].y, 6.0));
    REQUIRE(closeTo(r.plan.site.boundaries[0].gates[0].offset, 5.0));
}

TEST_CASE("a wall item slides along a wall that stays and moves with one that moves", "[core][move]") {
    Project p = objectsProject();
    addWallItem(p, 1.0);
    const Item before = *findItem(p.plan.floors[0], "i7");
    runMove(p, {"i7"}, {0.5, 0.3});
    const Item* slid = findItem(p.plan.floors[0], "i7");
    REQUIRE(closeTo(slid->x, before.x + 0.5));
    REQUIRE(closeTo(slid->y, before.y));
    REQUIRE(closeTo(slid->rotation, before.rotation));
    REQUIRE(slid->wall == std::optional<Id>("w1"));

    Project q = objectsProject();
    addWallItem(q, 1.0);
    const Item first = *findItem(q.plan.floors[0], "i7");
    runMove(q, {"w1", "i7"}, {0.0, -1.0});
    const Item* moved = findItem(q.plan.floors[0], "i7");
    REQUIRE(closeTo(moved->x, first.x));
    REQUIRE(closeTo(moved->y, first.y - 1.0));
}

TEST_CASE("a move that breaks a rule is refused and changes nothing", "[core][move]") {
    Project p = objectsProject();
    const Project before = p;
    // w1 would get 1.5 m long while the door needs 1.05 m to 1.95 m of it.
    const MoveBuild refused = makeMoveCommand(p.plan, std::vector<Id>{"p5"}, {-1.5, 0.0});
    REQUIRE(refused.status.code == ErrorCode::InvalidValue);
    REQUIRE_FALSE(refused.command);
    REQUIRE(p == before);

    Project curved = splitHouseProject();
    findWall(curved.plan.floors[0], "w1")->bulge = 1.0;
    const MoveBuild tooTight = makeMoveCommand(curved.plan, std::vector<Id>{"p5"}, {-2.9, 0.0});
    REQUIRE(tooTight.status.code == ErrorCode::InvalidValue);
    REQUIRE_FALSE(tooTight.command);
}

TEST_CASE("move refuses an empty list, an unknown id, two floors and a bad offset", "[core][move]") {
    Project p = objectsProject();
    addSecondFloor(p);
    addPoint(p.plan.floors[1], "p20", 1.0, 1.0);
    REQUIRE(makeMoveCommand(p.plan, std::vector<Id>{}, {1.0, 0.0}).status.code == ErrorCode::InvalidValue);
    REQUIRE(makeMoveCommand(p.plan, std::vector<Id>{"zzz"}, {1.0, 0.0}).status.code == ErrorCode::NotFound);
    REQUIRE(makeMoveCommand(p.plan, std::vector<Id>{"w1", "p20"}, {1.0, 0.0}).status.code == ErrorCode::InvalidValue);
    REQUIRE(makeMoveCommand(p.plan, std::vector<Id>{"w1"}, {std::nan(""), 0.0}).status.code == ErrorCode::InvalidValue);
}

TEST_CASE("a move built on a plan runs on the same plan with the same result", "[core][move]") {
    Project p = objectsProject();
    Project twin = p;
    MoveBuild build = makeMoveCommand(p.plan, std::vector<Id>{"r1", "i1"}, {0.25, 0.5});
    requireOk(build.status);
    requireOk(build.command->apply(p));
    MoveBuild again = makeMoveCommand(twin.plan, std::vector<Id>{"r1", "i1"}, {0.25, 0.5});
    requireOk(again.command->apply(twin));
    REQUIRE(p == twin);
}

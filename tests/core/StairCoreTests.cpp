#include "BuildFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/CommandStack.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/StairCores.h>
#include <plynth/core/Storeys.h>
#include <plynth/core/commands/FloorCommands.h>
#include <plynth/core/commands/StairCoreCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;

namespace {

// Three floors with the square room on the first and nothing on the others, ceiling 3 m, slab 0.2 m.
Project threeFloors()
{
    Project p = buildProject();
    p.plan.floors[0].items.clear();
    p.plan.floors[0].openings.clear();
    for (const char* id : {"f2", "f3"}) {
        Floor f;
        f.id = id;
        f.name = id;
        p.plan.floors.push_back(f);
    }
    return p;
}

// A 3 by 3 core standing east of the square, from the first to the third floor, with its door on the south side.
StairCore coreOutside()
{
    StairCore c;
    c.outline = rectangleOutline(6.0, 0.0, 3.0, 3.0);
    c.fromFloor = "f1";
    c.toFloor = "f3";
    c.doorEdge = *doorEdgeForSide(c.outline, "south");
    return c;
}

Project withCore()
{
    Project p = threeFloors();
    StairCore c = coreOutside();
    c.id = "sk1";
    p.plan.stairCores.push_back(c);
    return p;
}

}

TEST_CASE("doorEdgeForSide picks the edge that faces a side", "[stair_cores]")
{
    const std::vector<PlanXY> r = rectangleOutline(0.0, 0.0, 4.0, 2.0);
    CHECK(*doorEdgeForSide(r, "north") == 0);
    CHECK(*doorEdgeForSide(r, "east") == 1);
    CHECK(*doorEdgeForSide(r, "south") == 2);
    CHECK(*doorEdgeForSide(r, "west") == 3);
    CHECK_FALSE(doorEdgeForSide(r, "up").has_value());
}

TEST_CASE("a stair core is checked", "[stair_cores]")
{
    StairCore c = coreOutside();
    CHECK(checkStairCore(c).ok());
    StairCore bad = c;
    bad.thickness = 2.0;
    CHECK(checkStairCore(bad).code == ErrorCode::InvalidValue);
    bad = c;
    bad.doorEdge = 7;
    CHECK(checkStairCore(bad).code == ErrorCode::InvalidValue);
    bad = c;
    bad.outline = rectangleOutline(0.0, 0.0, 1.0, 3.0);
    bad.doorWidth = 1.2;
    bad.doorEdge = 0;
    CHECK(checkStairCore(bad).code == ErrorCode::InvalidValue);
    bad = c;
    bad.material = "no good";
    CHECK(checkStairCore(bad).code == ErrorCode::InvalidValue);
    bad = c;
    bad.outline.resize(2);
    CHECK(checkStairCore(bad).code == ErrorCode::InvalidValue);
}

TEST_CASE("stair core commands add, change, remove and undo", "[stair_cores][commands]")
{
    Project p = threeFloors();
    const Project before = p;
    CommandStack stack;
    auto add = std::make_unique<AddStairCoreCommand>(coreOutside());
    const AddStairCoreCommand* addPtr = add.get();
    requireOk(stack.push(std::move(add), p));
    requirePlanValid(p.plan);
    REQUIRE(p.plan.stairCores.size() == 1);
    const Id id = addPtr->newStairCoreId();
    CHECK(id.rfind("sk", 0) == 0);
    CHECK(p.plan.stairCores[0].id == id);

    StairCore values = coreOutside();
    values.thickness = 0.3;
    values.toFloor = "f2";
    requireOk(stack.push(std::make_unique<SetStairCoreCommand>(id, values), p));
    CHECK(p.plan.stairCores[0].thickness == Approx(0.3));
    CHECK(p.plan.stairCores[0].id == id);

    requireOk(stack.push(std::make_unique<RemoveStairCoreCommand>(id), p));
    CHECK(p.plan.stairCores.empty());
    stack.undo(p);
    CHECK(p.plan.stairCores.size() == 1);
    stack.undo(p);
    CHECK(p.plan.stairCores[0].thickness == Approx(0.2));
    stack.undo(p);
    CHECK(p.plan == before.plan);
    stack.redo(p);
    CHECK(p.plan.stairCores[0].id == id);
}

TEST_CASE("stair core commands refuse what does not fit", "[stair_cores][commands]")
{
    Project p = threeFloors();
    const Project before = p;
    StairCore c = coreOutside();
    c.toFloor = "f9";
    CHECK(AddStairCoreCommand(c).apply(p).code == ErrorCode::NotFound);
    c = coreOutside();
    c.fromFloor = "f3";
    c.toFloor = "f1";
    CHECK(AddStairCoreCommand(c).apply(p).code == ErrorCode::InvalidValue);
    c = coreOutside();
    c.outline = {{0.0, 0.0}, {3.0, 3.0}, {3.0, 0.0}, {0.0, 3.0}};
    c.doorEdge = 0;
    CHECK(AddStairCoreCommand(c).apply(p).code == ErrorCode::InvalidValue);
    CHECK(SetStairCoreCommand("sk9", coreOutside()).apply(p).code == ErrorCode::NotFound);
    CHECK(RemoveStairCoreCommand("sk9").apply(p).code == ErrorCode::NotFound);
    CHECK(p.plan == before.plan);
}

TEST_CASE("stair cores are written only when there are some and read back", "[stair_cores][json]")
{
    Project p = threeFloors();
    CHECK_FALSE(planToJson(p.plan).contains("stair_cores"));
    p = withCore();
    p.plan.stairCores[0].material = "plaster";
    const Json json = planToJson(p.plan);
    REQUIRE(json.contains("stair_cores"));
    const PlanRead read = planFromJson(json);
    requireOk(read.status);
    CHECK(read.plan == p.plan);
    CHECK(read.plan.stairCores[0].material == std::optional<std::string>("plaster"));
    CHECK(read.plan.stairCores[0].doorEdge == 2);
}

TEST_CASE("a stair core refuses a file value that is wrong", "[stair_cores][json]")
{
    Json json = planToJson(withCore().plan);
    json["stair_cores"][0]["door_edge"] = 1.5;
    CHECK_FALSE(planFromJson(json).status.ok());
    json = planToJson(withCore().plan);
    json["stair_cores"][0]["thickness"] = 5.0;
    CHECK_FALSE(planFromJson(json).status.ok());
    json = planToJson(withCore().plan);
    json["stair_cores"][0]["colour"] = "red";
    CHECK_FALSE(planFromJson(json).status.ok());
}

TEST_CASE("the build copy has the walls, door and rooms of the core on each floor", "[stair_cores]")
{
    const Project p = withCore();
    const Project built = withStairCores(p);
    CHECK(p.plan.floors[1].walls.empty());
    for (std::size_t i = 0; i < 3; ++i) {
        const Floor& f = built.plan.floors[i];
        const std::size_t own = i == 0 ? 4u : 0u;
        CHECK(f.walls.size() == own + 4);
        CHECK(f.points.size() == own + 4);
        CHECK(f.openings.size() == (i == 0 ? 0u : 0u) + 1);
        const Wall* wall = findWall(f, "sk1_" + f.id + "_w2");
        REQUIRE(wall != nullptr);
        CHECK(wall->thickness == Approx(0.2));
        const Opening* door = findOpening(f, "sk1_" + f.id + "_d");
        REQUIRE(door != nullptr);
        CHECK(door->wall == "sk1_" + f.id + "_w2");
        CHECK(door->offset == Approx(1.5));
        CHECK(door->type == OpeningType::Door);
    }
    CHECK(built.plan.floors[0].rooms.size() == 3);
    CHECK(built.plan.floors[1].rooms.empty());
    CHECK(built.plan.floors[2].rooms.size() == 1);
    CHECK_FALSE(built.plan.floors[2].rooms[0].dressing);
}

TEST_CASE("the door swings out of the core whichever way the outline turns", "[stair_cores]")
{
    for (const bool reversed : {false, true}) {
        Project p = withCore();
        StairCore& c = p.plan.stairCores[0];
        if (reversed) {
            std::reverse(c.outline.begin(), c.outline.end());
            c.doorEdge = *doorEdgeForSide(c.outline, "south");
        }
        const Project built = withStairCores(p);
        const Floor& f = built.plan.floors[1];
        const Opening* door = findOpening(f, "sk1_f2_d");
        REQUIRE(door != nullptr);
        const Wall* wall = findWall(f, door->wall);
        const Vec2 a = positionOf(*findPoint(f, wall->from));
        const Vec2 b = positionOf(*findPoint(f, wall->to));
        const double side = door->swing == WallSide::Right ? 1.0 : -1.0;
        const double length = distance(a, b);
        const Vec2 out{(a.x + b.x) / 2.0 - (b.y - a.y) / length * side * 0.1, (a.y + b.y) / 2.0 + (b.x - a.x) / length * side * 0.1};
        CHECK(out.y > 3.0);
    }
}

TEST_CASE("a core with unknown floors or a crossing outline is left out", "[stair_cores]")
{
    Project p = withCore();
    p.plan.stairCores[0].toFloor = "f9";
    CHECK(withStairCores(p).plan == p.plan);
    REQUIRE(stairCoreProblems(p.plan).size() == 1);
    CHECK(stairCoreProblems(p.plan)[0].code == "stair_core_floor_missing");

    p = withCore();
    p.plan.stairCores[0].outline = {{6.0, 0.0}, {9.0, 3.0}, {9.0, 0.0}, {6.0, 3.0}};
    p.plan.stairCores[0].doorEdge = 0;
    CHECK(withStairCores(p).plan == p.plan);
    REQUIRE(stairCoreProblems(p.plan).size() == 1);
    CHECK(stairCoreProblems(p.plan)[0].code == "stair_core_outline_invalid");
    CHECK(stairCoreProblems(p.plan)[0].error);
}

TEST_CASE("the shaft is the outline pushed in by half the thickness", "[stair_cores]")
{
    const Project p = withCore();
    const std::vector<Vec2> shaft = stairCoreShaft(p.plan.stairCores[0]);
    REQUIRE(shaft.size() == 4);
    CHECK(std::fabs(signedArea(shaft)) == Approx(2.8 * 2.8).margin(1e-6));
    CHECK(stairCoreShafts(p.plan, 0).size() == 1);
    CHECK(stairCoreShafts(p.plan, 1).size() == 1);
    CHECK(stairCoreShafts(p.plan, 2).empty());
    const std::vector<WorldPolygon> holes = stairCoreShaftHoles(p.plan, 0);
    REQUIRE(holes.size() == 1);
    CHECK(signedArea(holes[0].outline) == Approx(2.8 * 2.8).margin(1e-6));
    CHECK(holes[0].outline.front().y <= 0.0);
}

TEST_CASE("the slab of each floor but the top has the shaft cut through it", "[stair_cores]")
{
    const Project p = withStairCores(withCore());
    const std::vector<double> levels = floorElevations(p.plan);
    for (std::size_t i = 0; i < 3; ++i) {
        const SlabBuild slab = slabBuild(p.plan, i, levels);
        std::size_t holes = 0;
        for (const WorldPolygon& polygon : slab.polygons) holes += polygon.holes.size();
        if (i < 2) {
            CHECK(holes >= 1);
            double cut = 0.0;
            for (const WorldPolygon& polygon : slab.polygons) {
                for (const auto& h : polygon.holes) cut += -signedArea(h);
            }
            CHECK(cut == Approx(2.8 * 2.8).margin(1e-3));
        }
    }
    const SlabBuild top = slabBuild(p.plan, 2, levels);
    double area = 0.0;
    for (const WorldPolygon& polygon : top.polygons) area += signedArea(polygon.outline);
    CHECK(area > 0.0);
}

TEST_CASE("a plan without cores builds exactly as before", "[stair_cores]")
{
    const Project p = threeFloors();
    const BuildPlan a = makeBuildPlan(p, BuildAssetSource{});
    Project q = p;
    q.plan.stairCores.clear();
    const BuildPlan b = makeBuildPlan(q, BuildAssetSource{});
    CHECK(a.floors == b.floors);
    CHECK(a.problems.size() == b.problems.size());
}

TEST_CASE("the build of a core makes walls, a door cut and slab shafts on every floor", "[stair_cores][build]")
{
    const BuildPlan plan = makeBuildPlan(withCore(), BuildAssetSource{});
    REQUIRE(plan.floors.size() == 3);
    for (std::size_t i = 0; i < 3; ++i) {
        const FloorBuild& f = plan.floors[i];
        const std::size_t own = i == 0 ? 1u : 0u;
        CHECK(f.wallSolids.size() == own + 1);
        REQUIRE(f.openings.size() == 1);
        CHECK(f.openings[0].id == "sk1_f" + std::to_string(i + 1) + "_d");
        CHECK(f.openings[0].type == OpeningType::Door);
    }
    CHECK(plan.floors[0].rooms.size() == 2);
    CHECK(plan.floors[1].rooms.empty());
    CHECK(plan.floors[2].rooms.size() == 1);
    // The room at the foot of the core keeps its floor and loses its ceiling to the shaft.
    const RoomBuild& foot = plan.floors[0].rooms[1];
    CHECK_FALSE(foot.polygons.empty());
    CHECK(foot.ceilingPolygons.empty());
    const RoomBuild& head = plan.floors[2].rooms[0];
    CHECK(head.polygons.empty());
    CHECK_FALSE(head.ceilingPolygons.empty());
    for (const BuildProblem& problem : plan.problems) CHECK(problem.code.rfind("stair_core", 0) != 0);
}

TEST_CASE("a core on one floor has walls and a door but no shaft", "[stair_cores][build]")
{
    Project p = withCore();
    p.plan.stairCores[0].toFloor = "f1";
    const BuildPlan plan = makeBuildPlan(p, BuildAssetSource{});
    CHECK(plan.floors[0].wallSolids.size() == 2);
    CHECK(plan.floors[1].wallSolids.empty());
    REQUIRE(plan.floors[0].rooms.size() == 2);
    CHECK_FALSE(plan.floors[0].rooms[1].polygons.empty());
    CHECK_FALSE(plan.floors[0].rooms[1].ceilingPolygons.empty());
}

TEST_CASE("a core that cannot be built is reported in the build", "[stair_cores][build]")
{
    Project p = withCore();
    p.plan.stairCores[0].fromFloor = "f9";
    const BuildPlan plan = makeBuildPlan(p, BuildAssetSource{});
    const auto found = std::find_if(plan.problems.begin(), plan.problems.end(),
                                    [](const BuildProblem& b) { return b.code == "stair_core_floor_missing"; });
    REQUIRE(found != plan.problems.end());
    CHECK(found->object == "sk1");
    CHECK(plan.floors[0].wallSolids.size() == 1);
}

TEST_CASE("changing the scale moves the outline of a core with the marks", "[stair_cores][commands]")
{
    Project p = withCore();
    p.plan.scale.pixelsPerMetre = 100.0;
    SetScaleCommand scale(200.0);
    requireOk(scale.apply(p));
    CHECK(p.plan.stairCores[0].outline[1].x == Approx(4.5));
    scale.undo(p);
    CHECK(p.plan.stairCores[0].outline[1].x == Approx(9.0));
}

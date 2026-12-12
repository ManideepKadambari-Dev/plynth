#include "BuildFixtures.h"
#include "SquareFixtures.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/WallCap.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace plynth;

namespace {

// A floor holding a 6 m square from y0 down to y 6, 3 m high, with 0.2 m walls and one room, its ids starting with the
// floor's.
Floor squareFloor(int n, double y0)
{
    const std::string f = "f" + std::to_string(n);
    Floor floor;
    floor.id = f;
    floor.name = "Floor " + std::to_string(n);
    floor.ceilingHeight = 3.0;
    floor.slabThickness = 0.2;
    floor.points = {{f + "p1", 0.0, y0, 0.0}, {f + "p2", 6.0, y0, 0.0}, {f + "p3", 6.0, 6.0, 0.0}, {f + "p4", 0.0, 6.0, 0.0}};
    Room room;
    room.id = f + "r1";
    for (int i = 0; i < 4; ++i) {
        Wall w;
        w.id = f + "w" + std::to_string(i + 1);
        w.from = f + "p" + std::to_string(i + 1);
        w.to = f + "p" + std::to_string((i + 1) % 4 + 1);
        w.thickness = 0.2;
        floor.walls.push_back(w);
        room.walls.push_back(w.id);
    }
    floor.rooms.push_back(room);
    return floor;
}

// Two floors with every wall of the first set to a height; the second starts at upperY0 on the plan.
Project house(double wallHeight, double upperY0 = 0.0)
{
    Project p = test::squareProjectWithWalls();
    p.plan.floors.clear();
    p.plan.floors.push_back(squareFloor(1, 0.0));
    p.plan.floors.push_back(squareFloor(2, upperY0));
    for (Wall& w : p.plan.floors[0].walls) w.height = wallHeight;
    return p;
}

// The ids of the capped walls.
std::vector<Id> cappedIds(const Plan& plan)
{
    std::vector<Id> ids;
    for (const CappedWall& c : cappedWalls(plan)) ids.push_back(c.wall);
    return ids;
}

}

TEST_CASE("A wall taller than its storey under the floor above is held to the ceiling", "[wallcap]")
{
    const Project p = house(3.4);
    const std::vector<CappedWall> capped = cappedWalls(p.plan);
    REQUIRE(capped.size() == 4);
    for (const CappedWall& c : capped) {
        CHECK(c.floor == "f1");
        CHECK(c.asked == 3.4);
        CHECK(c.built == 3.0);
    }
    const std::optional<Plan> held = withCappedWalls(p.plan);
    REQUIRE(held);
    for (const Wall& w : held->floors[0].walls) CHECK(w.height == 3.0);
    CHECK(p.plan.floors[0].walls[0].height == 3.4);

    const std::vector<BuildProblem> problems = cappedWallProblems(p.plan);
    REQUIRE(problems.size() == 4);
    CHECK(problems[0].code == "wall_above_storey");
    CHECK(problems[0].severity == BuildSeverity::Warning);
    CHECK(problems[0].object == "f1w1");
    CHECK(problems[0].message.find("3.40 m") != std::string::npos);

    // The build makes the walls 3 m high and reports each one.
    const BuildPlan plan = makeBuildPlan(p, test::sampleAssetSource());
    REQUIRE_FALSE(plan.floors.empty());
    for (const WallSolid& solid : plan.floors[0].wallSolids) CHECK(solid.height <= 3.0 + 1e-9);
    CHECK(std::count_if(plan.problems.begin(), plan.problems.end(),
                        [](const BuildProblem& b) { return b.code == "wall_above_storey"; }) == 4);
}

TEST_CASE("Only walls the floor above stands over are held", "[wallcap]")
{
    // The upper floor covers y 3 to 6 only: the front wall f1w1 at y 0 is open to the sky and keeps its height.
    const std::vector<Id> ids = cappedIds(house(3.4, 3.0).plan);
    CHECK(std::find(ids.begin(), ids.end(), "f1w1") == ids.end());
    CHECK(std::find(ids.begin(), ids.end(), "f1w3") != ids.end());

    // A wall no taller than its storey, and every wall of the top floor, are left alone.
    CHECK(cappedWalls(house(3.0).plan).empty());
    Project top = house(3.0);
    for (Wall& w : top.plan.floors[1].walls) w.height = 4.0;
    CHECK(cappedWalls(top.plan).empty());
    CHECK_FALSE(withCappedWalls(top.plan));
}

TEST_CASE("A wall under a void of the floor above keeps its height", "[wallcap]")
{
    Project p = house(3.4);
    FloorVoid v;
    v.id = "v1";
    v.outline = {{-1.0, -1.0}, {7.0, -1.0}, {7.0, 1.0}, {-1.0, 1.0}};
    p.plan.floors[1].voids.push_back(v);
    const std::vector<Id> ids = cappedIds(p.plan);
    CHECK(std::find(ids.begin(), ids.end(), "f1w1") == ids.end());
    CHECK(std::find(ids.begin(), ids.end(), "f1w2") != ids.end());
}

TEST_CASE("The walls of a double height room are left to its own rules", "[wallcap]")
{
    Project p = house(3.4);
    p.plan.floors[0].rooms[0].ceilingHeight = 6.0;
    CHECK(cappedWalls(p.plan).empty());
}

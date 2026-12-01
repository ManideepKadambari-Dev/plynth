#include "TestSupport.h"

#include <plynth/core/Command.h>
#include <plynth/core/commands/WallCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Approx;

namespace {

void addWall(Project& p, const std::string& id, const std::string& from, const std::string& to, double thickness = 0.3)
{
    Wall w;
    w.id = id;
    w.from = from;
    w.to = to;
    w.thickness = thickness;
    p.plan.floors[0].walls.push_back(w);
}

// A straight line p1 (0, 0), p2 (2, 0), p3 (5, 0) with walls w1 (p1 to p2, 2 m) and w2 (p2 to p3, 3 m), both
// 0.3 thick. When reversed, w2 is drawn the other way round, from p3 to p2.
Project lineProject(bool reversed = false)
{
    Project p = makeNewProject();
    Floor& f = p.plan.floors[0];
    f.points = {{"p1", 0.0, 0.0, 0.0}, {"p2", 2.0, 0.0, 0.0}, {"p3", 5.0, 0.0, 0.0}};
    addWall(p, "w1", "p1", "p2");
    if (reversed) {
        addWall(p, "w2", "p3", "p2");
    } else {
        addWall(p, "w2", "p2", "p3");
    }
    return p;
}

Opening openingOn(const std::string& id, const std::string& wall, double offset)
{
    Opening o;
    o.id = id;
    o.wall = wall;
    o.offset = offset;
    o.width = 0.8;
    o.type = OpeningType::Window;
    return o;
}

CladdingZone zone(const std::string& id, WallSide side, double start, double end)
{
    CladdingZone z;
    z.id = id;
    z.side = side;
    z.start = start;
    z.end = end;
    z.bottom = 0.0;
    z.top = 1.0;
    z.material = "oak_planks";
    return z;
}

void applyOk(Command& c, Project& p)
{
    const Status s = c.apply(p);
    INFO(s.message);
    REQUIRE(s.ok());
    plynth::test::requirePlanValid(p.plan);
}

void applyRefused(Command& c, Project& p, ErrorCode code)
{
    const Project before = p;
    const Status s = c.apply(p);
    INFO(s.message);
    REQUIRE(s.code == code);
    REQUIRE_FALSE(s.message.empty());
    REQUIRE(p == before);
}

}

TEST_CASE("JoinWallsCommand merges two walls in a line into the first wall", "[core][wall][join]")
{
    Project p = lineProject();
    Floor& f = p.plan.floors[0];
    f.openings = {openingOn("o1", "w1", 0.5), openingOn("o2", "w2", 1.0)};
    f.walls[1].cladding = {zone("cz1", WallSide::Right, 0.5, 2.0)};

    const Project before = p;
    JoinWallsCommand join("w1", "w2");
    applyOk(join, p);
    const Floor& after = p.plan.floors[0];
    REQUIRE(after.walls.size() == 1);
    CHECK(after.walls[0].id == "w1");
    CHECK(after.walls[0].from == "p1");
    CHECK(after.walls[0].to == "p3");
    CHECK(after.points.size() == 2);
    CHECK(findPoint(after, "p2") == nullptr);
    CHECK(join.keptWallId() == "w1");
    CHECK(join.removedWallId() == "w2");
    CHECK(join.removedPointId() == "p2");
    CHECK(findOpening(after, "o1")->wall == "w1");
    CHECK(findOpening(after, "o1")->offset == Approx(0.5));
    CHECK(findOpening(after, "o2")->wall == "w1");
    CHECK(findOpening(after, "o2")->offset == Approx(3.0));
    REQUIRE(after.walls[0].cladding.size() == 1);
    CHECK(after.walls[0].cladding[0].start == Approx(2.5));
    CHECK(after.walls[0].cladding[0].end == Approx(4.0));
    CHECK(after.walls[0].cladding[0].side == WallSide::Right);

    join.undo(p);
    REQUIRE(p == before);
    applyOk(join, p);
    REQUIRE(p.plan.floors[0].walls.size() == 1);
}

TEST_CASE("JoinWallsCommand keeps the first wall's id and moves the first wall's content along", "[core][wall][join]")
{
    Project p = lineProject();
    Floor& f = p.plan.floors[0];
    f.openings = {openingOn("o1", "w1", 0.5), openingOn("o2", "w2", 1.0)};
    JoinWallsCommand join("w2", "w1");
    applyOk(join, p);
    const Floor& after = p.plan.floors[0];
    REQUIRE(after.walls.size() == 1);
    CHECK(after.walls[0].id == "w2");
    CHECK(after.walls[0].from == "p1");
    CHECK(after.walls[0].to == "p3");
    CHECK(findOpening(after, "o1")->wall == "w2");
    CHECK(findOpening(after, "o1")->offset == Approx(0.5));
    CHECK(findOpening(after, "o2")->offset == Approx(3.0));
}

TEST_CASE("JoinWallsCommand mirrors what stood on a wall drawn the other way round", "[core][wall][join]")
{
    Project p = lineProject(true);
    Floor& f = p.plan.floors[0];
    Opening door = openingOn("o1", "w2", 1.0);
    door.type = OpeningType::Door;
    door.hinge = HingeEnd::Start;
    door.swing = WallSide::Right;
    door.depth = 0.05;
    f.openings = {door};
    f.walls[1].cladding = {zone("cz1", WallSide::Right, 0.5, 2.0)};

    const Project before = p;
    JoinWallsCommand join("w1", "w2");
    applyOk(join, p);
    const Floor& after = p.plan.floors[0];
    const Opening* o = findOpening(after, "o1");
    REQUIRE(o != nullptr);
    CHECK(o->wall == "w1");
    // w2 runs from x = 5 back to x = 2, so 1 m along it is x = 4, which is 4 m along the merged wall.
    CHECK(o->offset == Approx(4.0));
    CHECK(o->hinge == HingeEnd::End);
    CHECK(o->swing == WallSide::Left);
    REQUIRE(o->depth.has_value());
    CHECK(*o->depth == Approx(-0.05));
    const CladdingZone& z = after.walls[0].cladding.at(0);
    CHECK(z.side == WallSide::Left);
    CHECK(z.start == Approx(2.0 + 1.0));
    CHECK(z.end == Approx(2.0 + 2.5));

    join.undo(p);
    REQUIRE(p == before);
}

TEST_CASE("JoinWallsCommand moves wall items and slat screens and lists the wall once in a room", "[core][wall][join]")
{
    Project p = lineProject();
    Floor& f = p.plan.floors[0];
    f.points.push_back({"p4", 5.0, 3.0, 0.0});
    f.points.push_back({"p5", 0.0, 3.0, 0.0});
    addWall(p, "w3", "p3", "p4");
    addWall(p, "w4", "p4", "p5");
    addWall(p, "w5", "p5", "p1");
    Room r;
    r.id = "r1";
    r.walls = {"w1", "w2", "w3", "w4", "w5"};
    f.rooms = {r};
    Item item;
    item.id = "i1";
    item.asset = "picture";
    item.wall = "w2";
    item.room = "r1";
    item.x = 3.5;
    item.y = 0.1;
    item.z = 1.2;
    item.size = {0.4, 0.05, 0.4};
    f.items = {item};
    SlatScreen screen;
    screen.id = "sl1";
    screen.wall = "w2";
    screen.start = 1.0;
    screen.end = 2.0;
    f.slatScreens = {screen};

    const Project before = p;
    JoinWallsCommand join("w1", "w2");
    applyOk(join, p);
    const Floor& after = p.plan.floors[0];
    CHECK(after.rooms[0].walls == std::vector<Id>{"w1", "w3", "w4", "w5"});
    CHECK(after.items[0].wall.value_or("") == "w1");
    CHECK(after.slatScreens[0].wall == "w1");
    CHECK(*after.slatScreens[0].start == Approx(3.0));
    CHECK(*after.slatScreens[0].end == Approx(4.0));
    join.undo(p);
    REQUIRE(p == before);
}

TEST_CASE("JoinWallsCommand accepts walls a hair off a straight line and removes the middle point", "[core][wall][join]")
{
    Project p = lineProject();
    p.plan.floors[0].points[1].y = 0.005;
    JoinWallsCommand join("w1", "w2");
    applyOk(join, p);
    CHECK(p.plan.floors[0].walls.size() == 1);
}

TEST_CASE("JoinWallsCommand refuses walls that cannot be one wall and changes nothing", "[core][wall][join]")
{
    SECTION("unknown and same walls")
    {
        Project p = lineProject();
        JoinWallsCommand missing("w1", "w9");
        applyRefused(missing, p, ErrorCode::NotFound);
        JoinWallsCommand missingFirst("w9", "w1");
        applyRefused(missingFirst, p, ErrorCode::NotFound);
        JoinWallsCommand same("w1", "w1");
        applyRefused(same, p, ErrorCode::InvalidValue);
    }
    SECTION("walls that do not meet")
    {
        Project p = lineProject();
        p.plan.floors[0].points.push_back({"p4", 8.0, 0.0, 0.0});
        addWall(p, "w3", "p3", "p4");
        JoinWallsCommand join("w1", "w3");
        applyRefused(join, p, ErrorCode::InvalidValue);
    }
    SECTION("a third wall at the joint")
    {
        Project p = lineProject();
        p.plan.floors[0].points.push_back({"p4", 2.0, 3.0, 0.0});
        addWall(p, "w3", "p2", "p4");
        JoinWallsCommand join("w1", "w2");
        applyRefused(join, p, ErrorCode::InvalidValue);
    }
    SECTION("a corner")
    {
        Project p = lineProject();
        p.plan.floors[0].points[2].y = 1.0;
        JoinWallsCommand join("w1", "w2");
        applyRefused(join, p, ErrorCode::InvalidValue);
    }
    SECTION("a fold back onto the same line")
    {
        Project p = lineProject();
        p.plan.floors[0].points[2].x = 1.0;
        JoinWallsCommand join("w1", "w2");
        applyRefused(join, p, ErrorCode::InvalidValue);
    }
    SECTION("different thickness")
    {
        Project p = lineProject();
        p.plan.floors[0].walls[1].thickness = 0.2;
        JoinWallsCommand join("w1", "w2");
        applyRefused(join, p, ErrorCode::InvalidValue);
    }
    SECTION("different height")
    {
        Project p = lineProject();
        p.plan.floors[0].walls[1].height = 1.0;
        JoinWallsCommand join("w1", "w2");
        applyRefused(join, p, ErrorCode::InvalidValue);
        p.plan.floors[0].walls[0].height = 2.0;
        JoinWallsCommand other("w1", "w2");
        applyRefused(other, p, ErrorCode::InvalidValue);
    }
    SECTION("a curved wall")
    {
        Project p = lineProject();
        p.plan.floors[0].walls[1].bulge = 0.2;
        JoinWallsCommand join("w1", "w2");
        applyRefused(join, p, ErrorCode::InvalidValue);
    }
    SECTION("walls that already have another wall between the far ends")
    {
        Project p = lineProject();
        addWall(p, "w3", "p1", "p3");
        JoinWallsCommand join("w1", "w2");
        applyRefused(join, p, ErrorCode::AlreadyExists);
    }
}

TEST_CASE("JoinWallsCommand refuses different side materials with a message that names them", "[core][wall][join]")
{
    Project p = lineProject();
    p.plan.floors[0].walls[0].materialInside = "plaster";
    p.plan.floors[0].walls[1].materialInside = "brick";
    JoinWallsCommand inside("w1", "w2");
    applyRefused(inside, p, ErrorCode::InvalidValue);
    const Status s = JoinWallsCommand("w1", "w2").apply(p);
    CHECK(s.message.find("inside material") != std::string::npos);
    CHECK(s.message.find("plaster") != std::string::npos);
    CHECK(s.message.find("brick") != std::string::npos);

    p.plan.floors[0].walls[1].materialInside = "plaster";
    p.plan.floors[0].walls[0].materialOutside = "stucco";
    JoinWallsCommand outside("w1", "w2");
    applyRefused(outside, p, ErrorCode::InvalidValue);
    CHECK(JoinWallsCommand("w1", "w2").apply(p).message.find("outside material") != std::string::npos);

    p.plan.floors[0].walls[1].materialOutside = "stucco";
    JoinWallsCommand same("w1", "w2");
    applyOk(same, p);
    CHECK(p.plan.floors[0].walls[0].materialInside == std::optional<std::string>("plaster"));
    CHECK(p.plan.floors[0].walls[0].materialOutside == std::optional<std::string>("stucco"));
}

TEST_CASE("checkJoinWalls gives the same answer as the command", "[core][wall][join]")
{
    Project p = lineProject();
    CHECK(checkJoinWalls(p.plan.floors[0], "w1", "w2").ok());
    p.plan.floors[0].walls[1].thickness = 0.2;
    CHECK(checkJoinWalls(p.plan.floors[0], "w1", "w2").code == ErrorCode::InvalidValue);
    CHECK(checkJoinWalls(p.plan.floors[0], "w1", "w9").code == ErrorCode::NotFound);
}

TEST_CASE("JoinPointCommand merges the walls that meet when asked to", "[core][wall][join]")
{
    // w1 runs p1 (0, 0) to p2 (2, 0). w2 runs from p3 (2, 0.004) to p4 (5, 0). Dropping p3 on p2 makes them
    // meet end to end in a line.
    const auto make = [] {
        Project p = makeNewProject();
        Floor& f = p.plan.floors[0];
        f.points = {{"p1", 0.0, 0.0, 0.0}, {"p2", 2.0, 0.0, 0.0}, {"p3", 2.0, 0.004, 0.0}, {"p4", 5.0, 0.0, 0.0}};
        addWall(p, "w1", "p1", "p2");
        addWall(p, "w2", "p3", "p4");
        f.openings = {openingOn("o1", "w2", 1.0)};
        return p;
    };

    SECTION("merging on")
    {
        Project p = make();
        const Project before = p;
        JoinPointCommand join("p3", WallEnd::atPoint("p2"));
        join.setMergeWalls(true);
        applyOk(join, p);
        const Floor& f = p.plan.floors[0];
        REQUIRE(f.walls.size() == 1);
        CHECK(join.mergedWallId() == "w1");
        CHECK(f.walls[0].from == "p1");
        CHECK(f.walls[0].to == "p4");
        CHECK(f.points.size() == 2);
        CHECK(findOpening(f, "o1")->wall == "w1");
        CHECK(findOpening(f, "o1")->offset == Approx(3.0));
        join.undo(p);
        REQUIRE(p == before);
        applyOk(join, p);
        CHECK(p.plan.floors[0].walls.size() == 1);
    }
    SECTION("merging off keeps two walls")
    {
        Project p = make();
        JoinPointCommand join("p3", WallEnd::atPoint("p2"));
        applyOk(join, p);
        CHECK(p.plan.floors[0].walls.size() == 2);
        CHECK(join.mergedWallId().empty());
    }
    SECTION("walls that cannot join stay two walls")
    {
        Project p = make();
        p.plan.floors[0].walls[0].height = 2.0;
        JoinPointCommand join("p3", WallEnd::atPoint("p2"));
        join.setMergeWalls(true);
        applyOk(join, p);
        CHECK(p.plan.floors[0].walls.size() == 2);
        CHECK(join.mergedWallId().empty());
    }
    SECTION("a corner stays two walls")
    {
        Project p = make();
        p.plan.floors[0].points[3].y = 3.0;
        JoinPointCommand join("p3", WallEnd::atPoint("p2"));
        join.setMergeWalls(true);
        applyOk(join, p);
        CHECK(p.plan.floors[0].walls.size() == 2);
    }
}

namespace {

// One wall w1 from p1 (0, 0) to p2 (2, 0), 0.3 thick, and a loose point p3 at (5, 0) that a wall can reach.
Project singleWallProject()
{
    Project p = makeNewProject();
    p.plan.floors[0].points = {{"p1", 0.0, 0.0, 0.0}, {"p2", 2.0, 0.0, 0.0}, {"p3", 5.0, 0.0, 0.0}};
    addWall(p, "w1", "p1", "p2");
    return p;
}

}

TEST_CASE("AddWallCommand merges a wall drawn on in a straight line", "[core][wall][join]")
{
    Project p = singleWallProject();
    AddWallCommand add("p2", "p3", 0.3);
    add.setMergeWalls(true);
    applyOk(add, p);
    const Floor& f = p.plan.floors[0];
    REQUIRE(f.walls.size() == 1);
    CHECK(add.wallId() == "w1");
    CHECK(add.mergedAwayPointIds() == std::vector<Id>{"p2"});
    CHECK(f.walls[0].from == "p1");
    CHECK(f.walls[0].to == "p3");

    add.undo(p);
    REQUIRE(f.walls.size() == 1);
    CHECK(f.walls[0].to == "p2");
    CHECK(findPoint(f, "p2") != nullptr);

    applyOk(add, p);
    CHECK(f.walls.size() == 1);
    CHECK(f.walls[0].to == "p3");
}

TEST_CASE("AddWallCommand does not merge unless asked, at an angle or with another thickness", "[core][wall][join]")
{
    SECTION("merging off")
    {
        Project p = singleWallProject();
        AddWallCommand add("p2", "p3", 0.3);
        applyOk(add, p);
        CHECK(p.plan.floors[0].walls.size() == 2);
    }
    SECTION("at an angle")
    {
        Project p = singleWallProject();
        p.plan.floors[0].points[2].y = 2.0;
        AddWallCommand add("p2", "p3", 0.3);
        add.setMergeWalls(true);
        applyOk(add, p);
        CHECK(p.plan.floors[0].walls.size() == 2);
        CHECK(add.mergedAwayWallIds().empty());
    }
    SECTION("different thickness")
    {
        Project p = singleWallProject();
        AddWallCommand add("p2", "p3", 0.2);
        add.setMergeWalls(true);
        applyOk(add, p);
        CHECK(p.plan.floors[0].walls.size() == 2);
    }
    SECTION("a third wall at the point")
    {
        Project p = singleWallProject();
        p.plan.floors[0].points.push_back({"p4", 2.0, 3.0, 0.0});
        addWall(p, "w9", "p2", "p4");
        AddWallCommand add("p2", "p3", 0.3);
        add.setMergeWalls(true);
        applyOk(add, p);
        CHECK(p.plan.floors[0].walls.size() == 3);
    }
}

TEST_CASE("a wall that bridges two straight walls makes all three one wall", "[core][wall][join]")
{
    Project p = singleWallProject();
    p.plan.floors[0].points.push_back({"p4", 8.0, 0.0, 0.0});
    p.plan.floors[0].points.push_back({"p5", 11.0, 0.0, 0.0});
    addWall(p, "w3", "p4", "p5");
    AddWallCommand add("p2", "p4", 0.3);
    add.setMergeWalls(true);
    applyOk(add, p);
    const Floor& f = p.plan.floors[0];
    REQUIRE(f.walls.size() == 1);
    CHECK(add.wallId() == "w1");
    CHECK(add.mergedAwayWallIds().size() == 2);
    CHECK(f.walls[0].from == "p1");
    CHECK(f.walls[0].to == "p5");

    add.undo(p);
    CHECK(f.walls.size() == 2);
    CHECK(findPoint(f, "p2") != nullptr);
    CHECK(findPoint(f, "p4") != nullptr);
}

TEST_CASE("DrawWallCommand merges at an existing end and undoes in one step", "[core][wall][join]")
{
    Project p = singleWallProject();
    DrawWallCommand draw(p.plan.floors[0].id, WallEnd::atPoint("p2"), WallEnd::atPoint("p3"), 0.3);
    draw.setMergeWalls(true);
    applyOk(draw, p);
    const Floor& f = p.plan.floors[0];
    REQUIRE(f.walls.size() == 1);
    CHECK(draw.wallId() == "w1");
    CHECK(f.walls[0].to == "p3");

    draw.undo(p);
    REQUIRE(f.walls.size() == 1);
    CHECK(f.walls[0].to == "p2");
    applyOk(draw, p);
    CHECK(f.walls.size() == 1);
    CHECK(f.walls[0].to == "p3");

    Project q = singleWallProject();
    DrawWallCommand plain(q.plan.floors[0].id, WallEnd::atPoint("p2"), WallEnd::atPoint("p3"), 0.3);
    applyOk(plain, q);
    CHECK(q.plan.floors[0].walls.size() == 2);
}

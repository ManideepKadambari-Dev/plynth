#include "RoomFixtures.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/CommandStack.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/Stairs.h>
#include <plynth/core/Storeys.h>
#include <plynth/core/commands/StairCommands.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

using namespace plynth;
using namespace plynth::test;
using Catch::Approx;

namespace {

// A floor with a closed square room, its ids made from the floor number so several can share a plan.
Floor roomFloor(int n, double ceiling = 3.0)
{
    Floor f = squareFloorWithWalls();
    const std::string s = std::to_string(n);
    f.id = "f" + s;
    f.name = "Floor " + s;
    f.ceilingHeight = ceiling;
    f.slabThickness = 0.2;
    for (Point& p : f.points) p.id += "_" + s;
    for (Wall& w : f.walls) {
        w.id += "_" + s;
        w.from += "_" + s;
        w.to += "_" + s;
    }
    Room r;
    r.id = "r_" + s;
    for (const Wall& w : f.walls) r.walls.push_back(w.id);
    f.rooms = {r};
    return f;
}

// A U shaped stair that fits in the 4 by 4 room.
Stair uStair(const std::string& id = "s1")
{
    Stair s;
    s.id = id;
    s.type = "u_shape";
    s.x = 2.4;
    s.y = 0.3;
    return s;
}

// A plan of four floors, the stair on the first one reaching the fourth.
Plan towerPlan(std::optional<Id> reaches = Id("f4"))
{
    Plan plan;
    for (int n = 1; n <= 4; ++n) plan.floors.push_back(roomFloor(n));
    Stair s = uStair();
    s.toFloor = reaches;
    plan.floors[0].stairs = {s};
    return plan;
}

// The problems with a code.
std::vector<StairProblem> withCode(const std::vector<StairProblem>& all, const std::string& code)
{
    std::vector<StairProblem> out;
    for (const StairProblem& p : all) {
        if (p.code == code) out.push_back(p);
    }
    return out;
}

// Three empty floors f1 to f3 as a project.
Project threeFloorProject()
{
    Project p = makeNewProject();
    for (const char* id : {"f2", "f3"}) {
        Floor f;
        f.id = id;
        f.name = id;
        p.plan.floors.push_back(f);
    }
    return p;
}

}

TEST_CASE("a stair with a toFloor has a flight on every floor in between", "[stairs][floors]")
{
    const Plan plan = towerPlan();
    CHECK(continuedStairs(plan, plan.floors[0]).empty());
    for (std::size_t i : {1u, 2u}) {
        const std::vector<Stair> flights = continuedStairs(plan, plan.floors[i]);
        REQUIRE(flights.size() == 1);
        CHECK(flights[0].id == "s1");
        CHECK(flights[0].type == "u_shape");
        CHECK(flights[0].x == Approx(2.4));
        CHECK_FALSE(flights[0].toFloor.has_value());
    }
    CHECK(continuedStairs(plan, plan.floors[3]).empty());
    CHECK(stairsOnFloor(plan, plan.floors[1]).size() == 1);
    CHECK(stairsOnFloor(plan, plan.floors[0]).size() == 1);
    CHECK(hasStairFlights(plan));
}

TEST_CASE("a stair reaching the next floor or nothing has no extra flights", "[stairs][floors]")
{
    for (const std::optional<Id>& reaches : {std::optional<Id>(), std::optional<Id>("f2"), std::optional<Id>("nowhere"),
                                              std::optional<Id>("f1")}) {
        const Plan plan = towerPlan(reaches);
        CHECK_FALSE(hasStairFlights(plan));
        for (const Floor& f : plan.floors) CHECK(continuedStairs(plan, f).empty());
    }
}

TEST_CASE("withStairFlights writes the flights in and clears toFloor", "[stairs][floors]")
{
    const Plan plan = towerPlan();
    const Plan flat = withStairFlights(plan);
    REQUIRE(flat.floors.size() == 4);
    CHECK(flat.floors[0].stairs.size() == 1);
    CHECK(flat.floors[1].stairs.size() == 1);
    CHECK(flat.floors[2].stairs.size() == 1);
    CHECK(flat.floors[3].stairs.empty());
    for (const Floor& f : flat.floors) {
        for (const Stair& s : f.stairs) CHECK_FALSE(s.toFloor.has_value());
    }
    CHECK_FALSE(hasStairFlights(flat));

    const Plan plain = towerPlan(std::nullopt);
    CHECK(withStairFlights(plain) == plain);
}

TEST_CASE("every slab in between gets the hole", "[stairs][floors]")
{
    const Plan plan = towerPlan();
    const std::vector<double> levels = {0.0, 3.2, 6.4, 9.6};
    const StairLayout layout = stairLayout(plan, plan.floors[0], plan.floors[0].stairs[0]);
    REQUIRE(layout.status.ok());
    for (std::size_t i = 0; i < 3; ++i) {
        const SlabBuild slab = slabBuild(plan, i, levels);
        REQUIRE(slab.polygons.size() == 1);
        REQUIRE(slab.polygons[0].holes.size() == 1);
        CHECK(-signedArea(slab.polygons[0].holes[0]) == Approx(signedArea(layout.footprint)).margin(1e-6));
    }
    CHECK(slabBuild(plan, 3, levels).polygons[0].holes.empty());
}

TEST_CASE("without toFloor only the lower slab has a hole", "[stairs][floors]")
{
    const Plan plan = towerPlan(std::nullopt);
    const std::vector<double> levels = {0.0, 3.2, 6.4, 9.6};
    CHECK(slabBuild(plan, 0, levels).polygons[0].holes.size() == 1);
    CHECK(slabBuild(plan, 1, levels).polygons[0].holes.empty());
    CHECK(slabBuild(plan, 2, levels).polygons[0].holes.empty());
}

TEST_CASE("the flights arrive on each floor like the stairs below", "[stairs][floors]")
{
    const Plan plan = towerPlan();
    for (const char* id : {"f2", "f3", "f4"}) {
        const std::vector<StairLayout> arriving = stairsArrivingAt(plan, id);
        REQUIRE(arriving.size() == 1);
        CHECK(arriving[0].toFloor == id);
    }
    CHECK(stairsArrivingAt(towerPlan(std::nullopt), "f3").empty());
}

TEST_CASE("the build makes a flight and a hole on every floor in between", "[stairs][floors][build]")
{
    Project project = makeNewProject();
    project.plan = towerPlan();
    const BuildPlan built = makeBuildPlan(project, {});
    REQUIRE(built.floors.size() == 4);
    for (std::size_t i = 0; i < 3; ++i) {
        REQUIRE(built.floors[i].stairs.size() == 1);
        CHECK(built.floors[i].stairs[0].id == "s1");
        CHECK(built.floors[i].stairs[0].toFloor == project.plan.floors[i + 1].id);
        REQUIRE(built.floors[i].slab.polygons.size() == 1);
        CHECK(built.floors[i].slab.polygons[0].holes.size() == 1);
    }
    CHECK(built.floors[3].stairs.empty());
    for (std::size_t i = 1; i < 4; ++i) {
        REQUIRE(built.floors[i].rooms.size() == 1);
        REQUIRE(built.floors[i].rooms[0].polygons.size() == 1);
        CHECK(built.floors[i].rooms[0].polygons[0].holes.size() == 1);
    }

    Project plain = project;
    plain.plan.floors[0].stairs[0].toFloor.reset();
    const BuildPlan alone = makeBuildPlan(plain, {});
    CHECK(alone.floors[1].stairs.empty());
    CHECK(alone.floors[1].rooms[0].polygons[0].holes.size() == 1);
    CHECK(alone.floors[2].rooms[0].polygons[0].holes.empty());
}

TEST_CASE("flights of the same height line up", "[stairs][floors]")
{
    const Plan plan = towerPlan();
    CHECK(stairLineUpProblems(plan, plan.floors[0]).empty());
    CHECK(withCode(stairProblems(plan, plan.floors[1]), "stair_not_lined_up").empty());
    CHECK(stairLineUpProblems(plan, plan.floors[1]).empty());
}

TEST_CASE("a floor of another height breaks the line up and the message names it", "[stairs][floors]")
{
    Plan plan = towerPlan();
    plan.floors[1].ceilingHeight = 2.6;
    const std::vector<StairProblem> found = withCode(stairLineUpProblems(plan, plan.floors[0]), "stair_not_lined_up");
    REQUIRE(found.size() == 1);
    CHECK(found[0].stair == "s1");
    CHECK_FALSE(found[0].error);
    CHECK(found[0].message.find("Floor 2") != std::string::npos);
    CHECK(withCode(stairProblems(plan, plan.floors[0]), "stair_not_lined_up").size() == 1);
}

TEST_CASE("a stair on an in between floor that lies over the flight is reported", "[stairs][floors]")
{
    Plan plan = towerPlan();
    Stair other = uStair("s2");
    plan.floors[2].stairs = {other};
    const std::vector<StairProblem> found = withCode(stairLineUpProblems(plan, plan.floors[0]), "stair_overlaps_stair");
    REQUIRE_FALSE(found.empty());
    CHECK(found[0].message.find("s2") != std::string::npos);
}

TEST_CASE("a toFloor that is unknown or not above is reported and ignored", "[stairs][floors]")
{
    Plan unknown = towerPlan(Id("nowhere"));
    const auto missing = withCode(stairLineUpProblems(unknown, unknown.floors[0]), "stair_to_floor_unknown");
    REQUIRE(missing.size() == 1);
    CHECK_FALSE(missing[0].error);
    CHECK_FALSE(hasStairFlights(unknown));

    Plan below = towerPlan(Id("f1"));
    CHECK(withCode(stairLineUpProblems(below, below.floors[0]), "stair_to_floor_not_above").size() == 1);
}

TEST_CASE("problems of a flight on an in between floor are found on that floor", "[stairs][floors]")
{
    Plan plan = towerPlan();
    plan.floors[1].walls.clear();
    plan.floors[1].points.clear();
    plan.floors[1].rooms.clear();
    const std::vector<StairProblem> found = stairProblems(plan, plan.floors[1]);
    CHECK_FALSE(withCode(found, "stair_outside_floor").empty());
    const Plan plain = towerPlan(std::nullopt);
    CHECK(stairProblems(plain, plain.floors[1]).empty());
}

TEST_CASE("an end landing extends the climb and the hole", "[stairs][landings]")
{
    Stair plain = uStair();
    Stair landed = uStair();
    landed.landingEnd = 1.0;
    Plan a = towerPlan(std::nullopt);
    Plan b = towerPlan(std::nullopt);
    a.floors[0].stairs = {plain};
    b.floors[0].stairs = {landed};
    const StairLayout one = stairLayout(a, a.floors[0], plain);
    const StairLayout two = stairLayout(b, b.floors[0], landed);
    REQUIRE(one.status.ok());
    REQUIRE(two.status.ok());
    CHECK(two.steps.size() == one.steps.size() + 1);
    const StairStep& landing = two.steps.back();
    CHECK(landing.part == StairPart::Landing);
    CHECK(landing.bottom == Approx(0.0));
    CHECK(landing.top == Approx(two.rise));
    CHECK(signedArea(landing.outline) == Approx(1.0).margin(1e-9));
    CHECK(signedArea(two.footprint) == Approx(signedArea(one.footprint) + 1.0).margin(1e-6));
    CHECK(two.length == Approx(one.length + 1.0).margin(1e-9));
    CHECK(distance(two.arrival, one.arrival) == Approx(1.0).margin(1e-9));
}

TEST_CASE("a start landing lies before the first step, below the floor level, outside the hole", "[stairs][landings]")
{
    Stair plain = uStair();
    Stair landed = uStair();
    landed.landingStart = 0.8;
    Plan a = towerPlan(std::nullopt);
    Plan b = towerPlan(std::nullopt);
    a.floors[0].stairs = {plain};
    b.floors[0].stairs = {landed};
    const StairLayout one = stairLayout(a, a.floors[0], plain);
    const StairLayout two = stairLayout(b, b.floors[0], landed);
    REQUIRE(two.steps.size() == one.steps.size() + 1);
    const StairStep& landing = two.steps.back();
    CHECK(landing.part == StairPart::Landing);
    CHECK(landing.top == Approx(0.0));
    CHECK(landing.bottom == Approx(-0.2));
    CHECK(signedArea(landing.outline) == Approx(0.8).margin(1e-9));
    CHECK(two.footprint == one.footprint);
    CHECK(two.arrival.x == Approx(one.arrival.x));
    CHECK(two.arrival.y == Approx(one.arrival.y));
    for (const Vec2& p : landing.outline) CHECK(p.y <= Approx(0.3).margin(1e-9));
}

TEST_CASE("landings turn with an L shaped stair", "[stairs][landings]")
{
    Stair s = uStair();
    s.type = "l_shape";
    s.landingEnd = 1.2;
    Plan plan = towerPlan(std::nullopt);
    plan.floors[0].stairs = {s};
    Stair plainStair = s;
    plainStair.landingEnd.reset();
    Plan plainPlan = plan;
    plainPlan.floors[0].stairs = {plainStair};
    const StairLayout with = stairLayout(plan, plan.floors[0], s);
    const StairLayout without = stairLayout(plainPlan, plainPlan.floors[0], plainStair);
    REQUIRE(with.status.ok());
    CHECK(distance(with.arrival, without.arrival) == Approx(1.2).margin(1e-9));
    const std::size_t n = without.walkLine.size();
    const Vec2 before{without.walkLine[n - 1].x - without.walkLine[n - 2].x, without.walkLine[n - 1].y - without.walkLine[n - 2].y};
    const Vec2 extra{with.arrival.x - without.arrival.x, with.arrival.y - without.arrival.y};
    CHECK(before.x * extra.y - before.y * extra.x == Approx(0.0).margin(1e-9));
}

TEST_CASE("checkStair refuses bad landings and reaches", "[stairs][landings]")
{
    Stair s = uStair();
    s.landingEnd = 0.2;
    CHECK(checkStair(s).code == ErrorCode::InvalidValue);
    s.landingEnd = 3.5;
    CHECK(checkStair(s).code == ErrorCode::InvalidValue);
    s.landingEnd = 1.0;
    CHECK(checkStair(s).ok());
    s.type = "spiral";
    CHECK(checkStair(s).code == ErrorCode::InvalidValue);
    s.type = "ramp";
    CHECK(checkStair(s).code == ErrorCode::InvalidValue);
    s.type = "u_shape";
    s.rise = 1.0;
    CHECK(checkStair(s).code == ErrorCode::InvalidValue);
    s.landingEnd.reset();
    s.toFloor = "f3";
    CHECK(checkStair(s).code == ErrorCode::InvalidValue);
    s.rise.reset();
    CHECK(checkStair(s).ok());
    s.toFloor = "bad id!";
    CHECK(checkStair(s).code == ErrorCode::InvalidValue);
}

TEST_CASE("SetStairCommand sets the floor reached and the landings and undoes them", "[stairs][floors][commands]")
{
    Project p = threeFloorProject();
    AddStairCommand add("f1", uStair());
    requireOk(add.apply(p));
    const Project before = p;

    Stair values = p.plan.floors[0].stairs[0];
    values.toFloor = "f3";
    values.landingStart = 0.9;
    values.landingEnd = 1.1;
    SetStairCommand set("s1", values);
    requireOk(set.apply(p));
    REQUIRE(p.plan.floors[0].stairs[0].toFloor.has_value());
    CHECK(*p.plan.floors[0].stairs[0].toFloor == "f3");
    CHECK(*p.plan.floors[0].stairs[0].landingStart == Approx(0.9));
    CHECK(*p.plan.floors[0].stairs[0].landingEnd == Approx(1.1));
    CHECK(set.changes() == Change::Stairs);
    set.undo(p);
    CHECK(p.plan == before.plan);
}

TEST_CASE("a toFloor that is no floor or not above is refused by the commands", "[stairs][floors][commands]")
{
    Project p = threeFloorProject();
    Stair s = uStair();
    s.toFloor = "nowhere";
    CHECK(AddStairCommand("f1", s).apply(p).code == ErrorCode::NotFound);
    s.toFloor = "f1";
    CHECK(AddStairCommand("f1", s).apply(p).code == ErrorCode::InvalidValue);
    s.toFloor = "f3";
    AddStairCommand good("f1", s);
    requireOk(good.apply(p));

    Stair values = p.plan.floors[0].stairs[0];
    values.toFloor = "nowhere";
    const Project before = p;
    CHECK(SetStairCommand("s1", values).apply(p).code == ErrorCode::NotFound);
    CHECK(p.plan == before.plan);
    values.toFloor = "f1";
    CHECK(SetStairCommand("s1", values).apply(p).code == ErrorCode::InvalidValue);
    CHECK(p.plan == before.plan);
}

TEST_CASE("the plan file keeps the new stair fields and leaves them out when unused", "[stairs][floors][json]")
{
    Plan plan = towerPlan();
    plan.floors[0].stairs[0].landingStart = 0.7;
    plan.floors[0].stairs[0].landingEnd = 1.3;
    const Json json = planToJson(plan);
    const Json& stair = json["floors"][0]["stairs"][0];
    CHECK(stair["to_floor"] == "f4");
    CHECK(stair["landing_start"] == 0.7);
    CHECK(stair["landing_end"] == 1.3);
    const PlanRead read = planFromJson(json);
    REQUIRE(read.status.ok());
    CHECK(read.plan.floors[0].stairs[0] == plan.floors[0].stairs[0]);

    Plan plain = towerPlan(std::nullopt);
    const Json plainJson = planToJson(plain);
    const Json& plainStair = plainJson["floors"][0]["stairs"][0];
    CHECK_FALSE(plainStair.contains("to_floor"));
    CHECK_FALSE(plainStair.contains("landing_start"));
    CHECK_FALSE(plainStair.contains("landing_end"));
}

TEST_CASE("checkPlan refuses a landing outside its range", "[stairs][landings][json]")
{
    Plan plan = towerPlan(std::nullopt);
    plan.floors[0].stairs[0].landingEnd = 5.0;
    CHECK(checkPlan(plan).code == ErrorCode::InvalidValue);
    plan.floors[0].stairs[0].landingEnd = 1.0;
    CHECK(checkPlan(plan).ok());
}

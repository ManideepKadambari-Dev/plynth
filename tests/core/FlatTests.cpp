#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/CommandStack.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/Flats.h>
#include <plynth/core/Project.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/StairCores.h>
#include <plynth/core/commands/DeleteCommands.h>
#include <plynth/core/commands/FlatCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace plynth;

namespace {

// Two rooms side by side on floor f1, 4 by 4 metres each, split by the wall w7: r1 on the left (the flat's room)
// and r2 on the right, a hall. A door o1 stands on w7, a window o2 on w1. Floor f2 sits above.
Project twoRoomProject()
{
    Project p = makeNewProject();
    Floor f;
    f.id = "f1";
    f.name = "Floor 1";
    f.points = {{"p1", 0, 0, 0}, {"p2", 4, 0, 0}, {"p3", 8, 0, 0}, {"p4", 8, 4, 0}, {"p5", 4, 4, 0}, {"p6", 0, 4, 0}};
    const char* ends[7][2] = {{"p1", "p2"}, {"p2", "p3"}, {"p3", "p4"}, {"p4", "p5"}, {"p5", "p6"}, {"p6", "p1"}, {"p2", "p5"}};
    for (int i = 0; i < 7; ++i) {
        Wall w;
        w.id = "w" + std::to_string(i + 1);
        w.from = ends[i][0];
        w.to = ends[i][1];
        w.thickness = 0.2;
        f.walls.push_back(w);
    }
    Room r1;
    r1.id = "r1";
    r1.type = "living";
    r1.walls = {"w1", "w7", "w5", "w6"};
    Room r2;
    r2.id = "r2";
    r2.type = "hall";
    r2.walls = {"w2", "w3", "w4", "w7"};
    f.rooms = {r1, r2};
    Opening door;
    door.id = "o1";
    door.wall = "w7";
    door.offset = 2.0;
    Opening window;
    window.id = "o2";
    window.wall = "w1";
    window.offset = 2.0;
    window.type = OpeningType::Window;
    f.openings = {door, window};
    p.plan.floors[0] = f;
    Floor upper;
    upper.id = "f2";
    upper.name = "Floor 2";
    p.plan.floors.push_back(upper);
    return p;
}

// Adds a straight stair to floor f1 at a position.
void addStair(Project& p, double x, double y)
{
    Stair s;
    s.id = "s1";
    s.x = x;
    s.y = y;
    p.plan.floors[0].stairs.push_back(s);
}

// Adds a flat "Flat A" with room r1 and door o1 by command and returns its id.
Id addFlatA(Project& p)
{
    Flat f;
    f.name = "Flat A";
    f.rooms = {"r1"};
    f.frontDoor = "o1";
    AddFlatCommand add("f1", f);
    test::requireOk(add.apply(p));
    return add.newFlatId();
}

// The codes of the flat problems of floor f1.
std::vector<std::string> codes(const Project& p)
{
    std::vector<std::string> out;
    for (const BuildProblem& b : flatProblems(p.plan, p.plan.floors[0])) out.push_back(b.code);
    return out;
}

}

TEST_CASE("a flat is added, renamed, given rooms and a door, and removed, each with undo", "[core][flats]")
{
    Project p = twoRoomProject();
    AddFlatCommand add("f1", Flat{"ignored", "  Flat A  ", {}, std::nullopt});
    test::requireOk(add.apply(p));
    const Id id = add.newFlatId();
    CHECK(id.rfind("fa", 0) == 0);
    REQUIRE(p.plan.floors[0].flats.size() == 1);
    CHECK(p.plan.floors[0].flats[0].name == "Flat A");
    test::requirePlanValid(p.plan);

    SetFlatCommand set(id, Flat{"", "North flat", {"r1"}, "o1"});
    test::requireOk(set.apply(p));
    CHECK(p.plan.floors[0].flats[0].name == "North flat");
    CHECK(p.plan.floors[0].flats[0].rooms == std::vector<Id>{"r1"});
    CHECK(p.plan.floors[0].flats[0].frontDoor == "o1");
    CHECK(p.plan.floors[0].flats[0].id == id);
    set.undo(p);
    CHECK(p.plan.floors[0].flats[0].name == "Flat A");
    CHECK(p.plan.floors[0].flats[0].rooms.empty());
    test::requireOk(set.apply(p));

    RemoveFlatCommand remove(id);
    test::requireOk(remove.apply(p));
    CHECK(p.plan.floors[0].flats.empty());
    remove.undo(p);
    REQUIRE(p.plan.floors[0].flats.size() == 1);
    CHECK(p.plan.floors[0].flats[0].name == "North flat");

    add.undo(p);
    // add.undo removes the flat by id, so the one put back above goes too.
    CHECK(p.plan.floors[0].flats.empty());
    test::requireOk(add.apply(p));
    CHECK(add.newFlatId() == id);
}

TEST_CASE("flat commands refuse bad values and leave the plan alone", "[core][flats]")
{
    Project p = twoRoomProject();
    const Id id = addFlatA(p);
    const Plan before = p.plan;

    CHECK(AddFlatCommand("f9", Flat{}).apply(p).code == ErrorCode::NotFound);
    CHECK(AddFlatCommand("f1", Flat{"", "   ", {}, std::nullopt}).apply(p).code == ErrorCode::InvalidValue);
    CHECK(AddFlatCommand("f1", Flat{"", std::string(65, 'a'), {}, std::nullopt}).apply(p).code == ErrorCode::InvalidValue);
    CHECK(AddFlatCommand("f1", Flat{"", "B", {"r9"}, std::nullopt}).apply(p).code == ErrorCode::NotFound);
    CHECK(AddFlatCommand("f1", Flat{"", "B", {"r1"}, std::nullopt}).apply(p).code == ErrorCode::AlreadyExists);
    CHECK(AddFlatCommand("f1", Flat{"", "B", {"r2", "r2"}, std::nullopt}).apply(p).code == ErrorCode::InvalidValue);
    CHECK(AddFlatCommand("f1", Flat{"", "B", {}, "o9"}).apply(p).code == ErrorCode::NotFound);
    CHECK(AddFlatCommand("f1", Flat{"", "B", {}, "o2"}).apply(p).code == ErrorCode::InvalidValue);
    CHECK(SetFlatCommand("fa9", Flat{"", "B", {}, std::nullopt}).apply(p).code == ErrorCode::NotFound);
    CHECK(SetFlatCommand(id, Flat{"", "A", {"r2", "r1", "r1"}, std::nullopt}).apply(p).code == ErrorCode::InvalidValue);
    CHECK(RemoveFlatCommand("fa9").apply(p).code == ErrorCode::NotFound);
    CHECK(p.plan == before);
}

TEST_CASE("a room belongs to one flat only, and a flat can keep its own room when set again", "[core][flats]")
{
    Project p = twoRoomProject();
    const Id a = addFlatA(p);
    AddFlatCommand second("f1", Flat{"", "Flat B", {"r2"}, std::nullopt});
    test::requireOk(second.apply(p));
    CHECK(SetFlatCommand(second.newFlatId(), Flat{"", "Flat B", {"r1", "r2"}, std::nullopt}).apply(p).code == ErrorCode::AlreadyExists);
    test::requireOk(SetFlatCommand(a, Flat{"", "Flat A2", {"r1"}, "o1"}).apply(p));
    CHECK(flatOfRoom(p.plan.floors[0], "r2")->name == "Flat B");
    CHECK(flatOfRoom(p.plan.floors[0], "r9") == nullptr);
}

TEST_CASE("flats round trip through the plan file and fit the schema, and plans without flats stay as they were", "[core][flats][schema]")
{
    Project p = twoRoomProject();
    const Json none = planToJson(p.plan);
    CHECK_FALSE(none["floors"][0].contains("flats"));

    const Id id = addFlatA(p);
    const Json json = planToJson(p.plan);
    REQUIRE(json["floors"][0].contains("flats"));
    CHECK(json["floors"][0]["flats"][0]["front_door"] == "o1");
    CHECK(test::schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump())).empty());
    const PlanRead read = planFromJson(json);
    test::requireOk(read.status);
    CHECK(read.plan == p.plan);
    CHECK(read.plan.floors[0].flats[0].id == id);

    Plan noDoor = p.plan;
    noDoor.floors[0].flats[0].frontDoor.reset();
    const Json json2 = planToJson(noDoor);
    CHECK(json2["floors"][0]["flats"][0]["front_door"].is_null());
    CHECK(test::schemaProblem("plan.schema.json", nlohmann::json::parse(json2.dump())).empty());
    CHECK(planFromJson(json2).plan == noDoor);
}

TEST_CASE("checkPlan rejects flats that break the format and allows ones that point at nothing", "[core][flats]")
{
    Project p = twoRoomProject();
    addFlatA(p);
    test::requirePlanValid(p.plan);

    Plan bad = p.plan;
    bad.floors[0].flats[0].name = "";
    CHECK(checkPlan(bad).where == "/floors/0/flats/0/name");

    bad = p.plan;
    bad.floors[0].flats[0].id = "r1";
    CHECK_FALSE(checkPlan(bad).ok());

    bad = p.plan;
    bad.floors[0].flats[0].rooms = {"r1", "r1"};
    CHECK(checkPlan(bad).where == "/floors/0/flats/0/rooms/1");

    bad = p.plan;
    bad.floors[0].flats.push_back(Flat{"fa2", "B", {"r1"}, std::nullopt});
    CHECK_FALSE(checkPlan(bad).ok());

    bad = p.plan;
    bad.floors[0].flats[0].frontDoor = "not an id";
    CHECK(checkPlan(bad).where == "/floors/0/flats/0/front_door");

    Plan gone = p.plan;
    gone.floors[0].flats[0].rooms = {"r1", "r77"};
    gone.floors[0].flats[0].frontDoor = "o77";
    CHECK(checkPlan(gone).ok());
}

TEST_CASE("a flat with its door on a hall that reaches a stair has no problem", "[core][flats]")
{
    Project p = twoRoomProject();
    addStair(p, 5.0, 1.0);
    addFlatA(p);
    CHECK(codes(p).empty());
    CHECK(floorProblems(p.plan, p.plan.floors[0]).empty());
}

TEST_CASE("flat problems name what is wrong", "[core][flats]")
{
    Project p = twoRoomProject();
    addStair(p, 5.0, 1.0);

    SECTION("no rooms and no door")
    {
        AddFlatCommand add("f1", Flat{"", "Empty", {}, std::nullopt});
        test::requireOk(add.apply(p));
        CHECK(codes(p) == std::vector<std::string>{"flat_no_rooms"});
    }
    SECTION("no front door")
    {
        AddFlatCommand add("f1", Flat{"", "A", {"r1"}, std::nullopt});
        test::requireOk(add.apply(p));
        CHECK(codes(p) == std::vector<std::string>{"flat_no_front_door"});
    }
    SECTION("front door on a wall the flat does not have")
    {
        Opening door;
        door.id = "o3";
        door.wall = "w3";
        door.offset = 2.0;
        p.plan.floors[0].openings.push_back(door);
        AddFlatCommand add("f1", Flat{"", "A", {"r1"}, "o3"});
        test::requireOk(add.apply(p));
        CHECK(codes(p) == std::vector<std::string>{"flat_front_door_not_in_flat"});
    }
    SECTION("front door onto outdoors")
    {
        Opening door;
        door.id = "o3";
        door.wall = "w6";
        door.offset = 2.0;
        p.plan.floors[0].openings.push_back(door);
        AddFlatCommand add("f1", Flat{"", "A", {"r1"}, "o3"});
        test::requireOk(add.apply(p));
        CHECK(codes(p) == std::vector<std::string>{"flat_front_door_no_corridor"});
    }
    SECTION("the other room is not a hall")
    {
        p.plan.floors[0].rooms[1].type = "bedroom";
        addFlatA(p);
        CHECK(codes(p) == std::vector<std::string>{"flat_front_door_no_corridor"});
    }
    SECTION("the other room is part of the same flat")
    {
        AddFlatCommand add("f1", Flat{"", "A", {"r1", "r2"}, "o1"});
        test::requireOk(add.apply(p));
        CHECK(codes(p) == std::vector<std::string>{"flat_front_door_no_corridor"});
    }
    SECTION("the corridor is far from every stair")
    {
        p.plan.floors[0].stairs.clear();
        addStair(p, 30.0, 30.0);
        addFlatA(p);
        CHECK(codes(p) == std::vector<std::string>{"flat_corridor_no_stair"});
    }
    SECTION("no stair at all")
    {
        p.plan.floors[0].stairs.clear();
        addFlatA(p);
        CHECK(codes(p) == std::vector<std::string>{"flat_corridor_no_stair"});
    }
    SECTION("a room or door that is gone")
    {
        addFlatA(p);
        p.plan.floors[0].flats[0].rooms.push_back("r9");
        CHECK(codes(p) == std::vector<std::string>{"flat_room_missing"});
        p.plan.floors[0].flats[0].frontDoor = "o2";
        CHECK(codes(p) == std::vector<std::string>{"flat_room_missing", "flat_front_door_missing"});
    }
    SECTION("the problems are warnings on the flat")
    {
        addFlatA(p);
        p.plan.floors[0].stairs.clear();
        const auto problems = floorProblems(p.plan, p.plan.floors[0]);
        REQUIRE(problems.size() == 1);
        CHECK(problems[0].severity == BuildSeverity::Warning);
        CHECK(problems[0].object == p.plan.floors[0].flats[0].id);
        CHECK(problems[0].floor == "f1");
    }
}

TEST_CASE("a corridor reaches a stair through another hall joined by an opening", "[core][flats]")
{
    Project p = twoRoomProject();
    Floor& f = p.plan.floors[0];
    f.points.push_back({"p7", 12, 0, 0});
    f.points.push_back({"p8", 12, 4, 0});
    const char* ends[3][2] = {{"p3", "p7"}, {"p7", "p8"}, {"p8", "p4"}};
    for (int i = 0; i < 3; ++i) {
        Wall w;
        w.id = "w" + std::to_string(i + 8);
        w.from = ends[i][0];
        w.to = ends[i][1];
        w.thickness = 0.2;
        f.walls.push_back(w);
    }
    Room r3;
    r3.id = "r3";
    r3.type = "hall";
    r3.walls = {"w8", "w9", "w10", "w3"};
    f.rooms.push_back(r3);
    Opening link;
    link.id = "o3";
    link.wall = "w3";
    link.offset = 2.0;
    f.openings.push_back(link);
    addStair(p, 10.0, 1.0);
    addFlatA(p);
    CHECK(codes(p).empty());

    SECTION("the far room is not a corridor")
    {
        p.plan.floors[0].rooms[2].type = "storage";
        CHECK(codes(p) == std::vector<std::string>{"flat_corridor_no_stair"});
    }
    SECTION("nothing joins the halls")
    {
        std::erase_if(p.plan.floors[0].openings, [](const Opening& o) { return o.id == "o3"; });
        CHECK(codes(p) == std::vector<std::string>{"flat_corridor_no_stair"});
    }
}

TEST_CASE("a corridor that touches or opens onto a stair core reaches a stair", "[core][flats]")
{
    Project p = twoRoomProject();
    p.plan.floors[0].stairs.clear();
    addFlatA(p);
    CHECK(codes(p) == std::vector<std::string>{"flat_corridor_no_stair"});

    StairCore core;
    core.id = "sk1";
    core.outline = rectangleOutline(8.3, 0.5, 3.0, 3.0);
    core.fromFloor = "f1";
    core.toFloor = "f2";
    core.doorEdge = *doorEdgeForSide(core.outline, "west");

    SECTION("a core next to the corridor")
    {
        p.plan.stairCores.push_back(core);
        CHECK(codes(p).empty());
    }
    SECTION("a core that does not run through the floor")
    {
        core.fromFloor = "f2";
        p.plan.stairCores.push_back(core);
        CHECK(codes(p) == std::vector<std::string>{"flat_corridor_no_stair"});
    }
    SECTION("a core far from the corridor")
    {
        core.outline = rectangleOutline(30.0, 30.0, 3.0, 3.0);
        core.doorEdge = *doorEdgeForSide(core.outline, "west");
        p.plan.stairCores.push_back(core);
        CHECK(codes(p) == std::vector<std::string>{"flat_corridor_no_stair"});
    }
    SECTION("a core whose floor is missing")
    {
        core.toFloor = "f9";
        p.plan.stairCores.push_back(core);
        CHECK(codes(p) == std::vector<std::string>{"flat_corridor_no_stair"});
    }
}

TEST_CASE("a corridor reaches a stair whose extra flight stands on its floor", "[core][flats]")
{
    Project p = twoRoomProject();
    p.plan.floors.clear();
    Floor low;
    low.id = "f1";
    low.name = "Floor 1";
    Floor mid;
    mid.id = "f2";
    mid.name = "Floor 2";
    Floor flatFloor = twoRoomProject().plan.floors[0];
    flatFloor.id = "f3";
    flatFloor.name = "Floor 3";
    Floor top;
    top.id = "f4";
    top.name = "Floor 4";
    Stair s;
    s.id = "s1";
    s.x = 5.0;
    s.y = 1.0;
    low.stairs.push_back(s);
    p.plan.floors = {low, mid, flatFloor, top};
    Floor& upper = p.plan.floors[2];
    upper.flats.push_back(Flat{"fa1", "Flat A", {"r1"}, "o1"});

    const auto flatCodes = [&] {
        std::vector<std::string> out;
        for (const BuildProblem& b : flatProblems(p.plan, p.plan.floors[2])) out.push_back(b.code);
        return out;
    };
    CHECK(flatCodes() == std::vector<std::string>{"flat_corridor_no_stair"});
    p.plan.floors[0].stairs[0].toFloor = "f4";
    CHECK(flatCodes().empty());
}

TEST_CASE("deleting a room or the front door tidies the flat, and a flat can be named in a delete", "[core][flats]")
{
    Project p = twoRoomProject();
    addStair(p, 5.0, 1.0);
    addFlatA(p);
    const Id flat = p.plan.floors[0].flats[0].id;

    SECTION("the front door goes")
    {
        const std::vector<Id> ids{"o1"};
        DeleteBuild build = makeDeleteCommand(p.plan, ids);
        test::requireOk(build.status);
        CHECK(build.removes.flatsEdited == std::vector<Id>{flat});
        test::requireOk(build.command->apply(p));
        CHECK_FALSE(p.plan.floors[0].flats[0].frontDoor);
        CHECK(p.plan.floors[0].flats[0].rooms == std::vector<Id>{"r1"});
        build.command->undo(p);
        CHECK(p.plan.floors[0].flats[0].frontDoor == "o1");
    }
    SECTION("a room goes")
    {
        const std::vector<Id> ids{"r1"};
        DeleteBuild build = makeDeleteCommand(p.plan, ids);
        test::requireOk(build.status);
        test::requireOk(build.command->apply(p));
        CHECK(p.plan.floors[0].flats[0].rooms.empty());
        CHECK(codes(p) == std::vector<std::string>{"flat_no_rooms", "flat_front_door_not_in_flat"});
        build.command->undo(p);
        CHECK(p.plan.floors[0].flats[0].rooms == std::vector<Id>{"r1"});
    }
    SECTION("the flat is named")
    {
        const std::vector<Id> ids{flat};
        DeleteBuild build = makeDeleteCommand(p.plan, ids);
        test::requireOk(build.status);
        CHECK(build.removes.flats == std::vector<Id>{flat});
        test::requireOk(build.command->apply(p));
        CHECK(p.plan.floors[0].flats.empty());
        CHECK(p.plan.floors[0].rooms.size() == 2);
    }
    SECTION("a wall under the door")
    {
        const std::vector<Id> ids{"w7"};
        DeleteBuild build = makeDeleteCommand(p.plan, ids);
        test::requireOk(build.status);
        test::requireOk(build.command->apply(p));
        CHECK_FALSE(p.plan.floors[0].flats[0].frontDoor);
        CHECK(p.plan.floors[0].flats[0].rooms.empty());
    }
}

TEST_CASE("the command stack undoes and redoes a flat", "[core][flats]")
{
    Project p = twoRoomProject();
    CommandStack stack;
    Flat f;
    f.name = "Flat A";
    f.rooms = {"r1"};
    test::requireOk(stack.push(std::make_unique<AddFlatCommand>("f1", f), p));
    REQUIRE(p.plan.floors[0].flats.size() == 1);
    const Id id = p.plan.floors[0].flats[0].id;
    stack.undo(p);
    CHECK(p.plan.floors[0].flats.empty());
    test::requireOk(stack.redo(p));
    REQUIRE(p.plan.floors[0].flats.size() == 1);
    CHECK(p.plan.floors[0].flats[0].id == id);
}

TEST_CASE("each flat is an export group, and plans without flats get the same groups as before", "[core][flats][export]")
{
    Project p = twoRoomProject();
    p.settings.name = "Block";
    Item chair;
    chair.id = "i1";
    chair.asset = "chair";
    chair.room = "r1";
    Item lamp;
    lamp.id = "i2";
    lamp.asset = "lamp";
    lamp.room = "r2";
    p.plan.floors[0].items = {chair, lamp};

    const std::vector<ExportGroup> without = automaticExportGroups(p);
    for (const ExportGroup& g : without) CHECK(g.id.rfind("flat_", 0) != 0);

    const Id id = addFlatA(p);
    const std::vector<ExportGroup> with = automaticExportGroups(p);
    const auto flat = std::find_if(with.begin(), with.end(), [&](const ExportGroup& g) { return g.id == "flat_" + id; });
    REQUIRE(flat != with.end());
    CHECK(flat->name == "Flat Flat A");
    const auto holds = [&](const ExportGroup& g, std::string_view kind, const Id& member) {
        return std::find(g.members.begin(), g.members.end(), ExportMember{std::string(kind), member}) != g.members.end();
    };
    CHECK(holds(*flat, kKindFloor, "r1"));
    CHECK(holds(*flat, kKindCeiling, "r1"));
    CHECK(holds(*flat, kKindItem, "i1"));
    CHECK(holds(*flat, kKindDoor, "o1"));
    CHECK_FALSE(holds(*flat, kKindFloor, "r2"));
    CHECK_FALSE(holds(*flat, kKindItem, "i2"));

    // The flat's members are in no other group.
    for (const ExportGroup& g : with) {
        if (&g == &*flat) continue;
        CHECK_FALSE(holds(g, kKindFloor, "r1"));
        CHECK_FALSE(holds(g, kKindItem, "i1"));
    }
    // The other room's items and floor stay where they were.
    const auto surfaces = std::find_if(with.begin(), with.end(), [](const ExportGroup& g) { return g.id == "surfaces"; });
    REQUIRE(surfaces != with.end());
    CHECK(holds(*surfaces, kKindFloor, "r2"));
    CHECK(std::any_of(with.begin(), with.end(), [&](const ExportGroup& g) { return holds(g, kKindItem, "i2"); }));
    CHECK(std::count_if(with.begin(), with.end(), [](const ExportGroup& g) { return g.rest; }) == 1);
}

TEST_CASE("a flat name with other characters still makes a valid group name", "[core][flats][export]")
{
    Project p = twoRoomProject();
    AddFlatCommand add("f1", Flat{"", "Wohnung \xC3\xA4 #1", {"r1"}, std::nullopt});
    test::requireOk(add.apply(p));
    const std::vector<ExportGroup> groups = automaticExportGroups(p);
    const auto flat = std::find_if(groups.begin(), groups.end(), [](const ExportGroup& g) { return g.id.rfind("flat_", 0) == 0; });
    REQUIRE(flat != groups.end());
    CHECK(flat->name == "Flat Wohnung  1");

    AddFlatCommand symbols("f1", Flat{"", "\xC3\xA4\xC3\xB6", {"r2"}, std::nullopt});
    test::requireOk(symbols.apply(p));
    const std::vector<ExportGroup> again = automaticExportGroups(p);
    CHECK(std::any_of(again.begin(), again.end(), [&](const ExportGroup& g) { return g.name == "Flat " + symbols.newFlatId(); }));
}

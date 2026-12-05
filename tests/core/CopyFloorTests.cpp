#include "TestSupport.h"

#include <plynth/core/CommandStack.h>
#include <plynth/core/commands/FloorCommands.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;

namespace {

// Every id of a floor's objects.
std::vector<Id> idsOf(const Floor& f)
{
    std::vector<Id> out;
    for (const auto& x : f.points) out.push_back(x.id);
    for (const auto& x : f.walls) {
        out.push_back(x.id);
        for (const auto& c : x.cladding) out.push_back(c.id);
    }
    for (const auto& x : f.rooms) out.push_back(x.id);
    for (const auto& x : f.openings) out.push_back(x.id);
    for (const auto& x : f.items) out.push_back(x.id);
    for (const auto& x : f.stairs) out.push_back(x.id);
    for (const auto& x : f.lights) out.push_back(x.id);
    for (const auto& x : f.decks) out.push_back(x.id);
    for (const auto& x : f.railings) out.push_back(x.id);
    for (const auto& x : f.canopies) out.push_back(x.id);
    for (const auto& x : f.dormers) out.push_back(x.id);
    for (const auto& x : f.lightStrips) out.push_back(x.id);
    for (const auto& x : f.slatScreens) out.push_back(x.id);
    return out;
}

// f1 with a stair, cladding, a light, a deck and railing, a light strip along the stair, a slat screen and an
// item standing on another, then an empty f2 on top.
Project buildingProject()
{
    Project p = makeNewProject();
    p.plan = fullPlan();
    Floor& f = p.plan.floors[0];
    f.slabThickness = 0.3;
    f.imageOffset = {1.0, 2.0};
    f.walls[0].cladding.push_back({"cz1", WallSide::Right, 0.2, 1.0, 0.0, 1.5, 0.02, "wood"});
    Stair s;
    s.id = "s1";
    s.x = 1.0;
    s.y = 1.0;
    Stair outside;
    outside.id = "s2";
    outside.rise = 0.6;
    f.stairs = {s, outside};
    LightMarker l;
    l.id = "l1";
    l.room = "r1";
    l.z = 2.0;
    f.lights = {l};
    Deck d;
    d.id = "dk1";
    d.outline = {{0, 0}, {2, 0}, {2, 2}};
    f.decks = {d};
    Railing r;
    r.id = "rl1";
    r.points = {{0, 0}, {2, 0}};
    r.host = "dk1";
    f.railings = {r};
    LightStrip strip;
    strip.id = "ls1";
    strip.kind = LightStripKind::Step;
    strip.stair = "s1";
    strip.z = 2.0;
    LightStrip cove;
    cove.id = "ls2";
    cove.points = {{0, 0}, {1, 0}};
    cove.z = 2.0;
    f.lightStrips = {strip, cove};
    SlatScreen sl;
    sl.id = "sl1";
    sl.wall = "w1";
    f.slatScreens = {sl};
    Item on;
    on.id = "i3";
    on.asset = "lamp";
    on.x = 1.5;
    on.y = 1.0;
    on.z = 0.85;
    on.size = {0.3, 0.3, 0.4};
    on.on = "i1";
    f.items.push_back(on);
    RoofSection rs;
    rs.id = "rf1";
    rs.floor = "f1";
    rs.x = 1.0;
    rs.y = 1.0;
    rs.settings.type = "gable";
    p.plan.roofSections = {rs};
    requirePlanValid(p.plan);
    return p;
}

}

TEST_CASE("Copying a floor above makes a new floor with fresh ids and correct references", "[floor][copy]")
{
    Project p = buildingProject();
    const Project before = p;
    CopyFloorCommand c("f1", 1);
    requireOk(c.apply(p));
    requirePlanValid(p.plan);
    REQUIRE(p.plan.floors.size() == 3);
    REQUIRE(p.plan.floors[1].id == c.targetFloorIds().at(0));
    REQUIRE(p.plan.floors[2].id == "f2");

    const Floor& src = p.plan.floors[0];
    const Floor& copy = p.plan.floors[1];
    REQUIRE(copy.name != src.name);
    REQUIRE(copy.ceilingHeight == src.ceilingHeight);
    REQUIRE(copy.slabThickness == 0.3);
    REQUIRE(copy.imageOffset == src.imageOffset);
    REQUIRE(copy.image == src.image);
    REQUIRE(copy.points.size() == src.points.size());
    REQUIRE(copy.walls.size() == src.walls.size());
    REQUIRE(copy.openings.size() == src.openings.size());
    REQUIRE(copy.items.size() == src.items.size());
    REQUIRE(copy.points[1].x == src.points[1].x);
    REQUIRE(copy.points[1].cornerRadius == 0.15);
    REQUIRE(copy.walls[1].bulge == src.walls[1].bulge);
    REQUIRE(copy.walls[0].cladding.size() == 1);

    std::set<Id> all;
    for (const Floor& f : p.plan.floors) {
        for (const Id& id : idsOf(f)) REQUIRE(all.insert(id).second);
    }

    REQUIRE(copy.walls[0].from == copy.points[0].id);
    REQUIRE(copy.rooms[0].walls[0] == copy.walls[0].id);
    REQUIRE(copy.openings[0].wall == copy.walls[0].id);
    REQUIRE(copy.items[0].room == copy.rooms[0].id);
    REQUIRE(copy.items[1].wall == copy.walls[2].id);
    REQUIRE(copy.items[2].on == copy.items[0].id);
    REQUIRE(copy.lights[0].room == copy.rooms[0].id);
    REQUIRE(copy.railings[0].host == copy.decks[0].id);
    REQUIRE(copy.lightStrips[0].stair == copy.stairs[0].id);
    REQUIRE(copy.slatScreens[0].wall == copy.walls[0].id);
    REQUIRE(p.plan.floors[0] == before.plan.floors[0]);

    REQUIRE(p.plan.roofSections.size() == 2);
    REQUIRE(p.plan.roofSections[1].floor == copy.id);
    REQUIRE(p.plan.roofSections[1].id != "rf1");
    REQUIRE(p.plan.roofSections[1].settings.type == "gable");
}

TEST_CASE("Copying a floor several times adds floors in order above the source", "[floor][copy]")
{
    Project p = buildingProject();
    CopyFloorCommand c("f1", 3);
    requireOk(c.apply(p));
    requirePlanValid(p.plan);
    REQUIRE(p.plan.floors.size() == 5);
    REQUIRE(c.targetFloorIds().size() == 3);
    for (std::size_t i = 0; i < 3; ++i) REQUIRE(p.plan.floors[1 + i].id == c.targetFloorIds()[i]);
    REQUIRE(p.plan.floors[4].id == "f2");
    std::set<std::string> names;
    for (const Floor& f : p.plan.floors) REQUIRE(names.insert(f.name).second);
}

TEST_CASE("Undo takes the copy away and redo gives the same ids", "[floor][copy]")
{
    Project p = buildingProject();
    const Project before = p;
    CopyFloorCommand c("f1", 2);
    requireOk(c.apply(p));
    const Project after = p;
    c.undo(p);
    REQUIRE(p == before);
    requireOk(c.apply(p));
    REQUIRE(p == after);

    Project q = buildingProject();
    CommandStack stack;
    requireOk(stack.push(std::make_unique<CopyFloorCommand>("f1", 1), q));
    const Project done = q;
    stack.undo(q);
    REQUIRE(q == before);
    requireOk(stack.redo(q));
    REQUIRE(q == done);
}

TEST_CASE("A stair that climbs to the next floor is not copied onto the top floor", "[floor][copy]")
{
    Project p = buildingProject();
    CopyFloorCommand c("f1", 0, {"f2"}, true);
    requireOk(c.apply(p));
    requirePlanValid(p.plan);
    const Floor& top = p.plan.floors[1];
    REQUIRE(top.id == "f2");
    REQUIRE(top.stairs.size() == 1);
    REQUIRE(top.stairs[0].rise.has_value());
    REQUIRE(c.skippedStairs().size() == 1);
    REQUIRE(c.skippedStairs()[0] == SkippedStair{"f2", "s1"});
    REQUIRE(top.lightStrips.size() == 1);
    REQUIRE(top.lightStrips[0].kind == LightStripKind::Cove);
}

TEST_CASE("A copy with a floor above it keeps its stairs", "[floor][copy]")
{
    Project p = buildingProject();
    CopyFloorCommand c("f1", 1);
    requireOk(c.apply(p));
    REQUIRE(c.skippedStairs().empty());
    REQUIRE(p.plan.floors[1].stairs.size() == 2);
}

TEST_CASE("Copying the top floor upward skips the stairs on the new top", "[floor][copy]")
{
    Project p = buildingProject();
    CopyFloorCommand first("f1", 0, {"f2"});
    requireOk(first.apply(p));
    Stair up;
    up.id = "sx";
    p.plan.floors[1].stairs.push_back(up);
    CopyFloorCommand c("f2", 1);
    requireOk(c.apply(p));
    requirePlanValid(p.plan);
    REQUIRE(p.plan.floors.size() == 3);
    REQUIRE(c.skippedStairs().size() == 1);
    REQUIRE(c.skippedStairs()[0].stair == "sx");
    REQUIRE(p.plan.floors[2].stairs.size() == 1);
    REQUIRE(p.plan.floors[2].stairs[0].rise.has_value());
}

TEST_CASE("Copying onto an existing floor with things on it needs replace", "[floor][copy]")
{
    Project p = buildingProject();
    CopyFloorCommand a("f1", 0, {"f2"});
    requireOk(a.apply(p));
    const Project before = p;
    CopyFloorCommand again("f1", 0, {"f2"});
    const Status s = again.apply(p);
    REQUIRE(s.code == ErrorCode::InvalidValue);
    REQUIRE(p == before);
    CopyFloorCommand replace("f1", 0, {"f2"}, true);
    requireOk(replace.apply(p));
    requirePlanValid(p.plan);
    REQUIRE(p.plan.floors[1].id == "f2");
    REQUIRE(p.plan.floors[1].name == "Upstairs");
    REQUIRE(p.plan.floors[1].points.size() == p.plan.floors[0].points.size());
    REQUIRE(p.plan.roofSections.size() == 2);
    replace.undo(p);
    REQUIRE(p == before);
}

TEST_CASE("A floor with only a void or a fixture set on it counts as having things on it", "[floor][copy]")
{
    Project withVoid = buildingProject();
    FloorVoid v;
    v.id = "vd9";
    v.outline = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    withVoid.plan.floors[1].voids = {v};
    const Project voidBefore = withVoid;
    CopyFloorCommand ontoVoid("f1", 0, {"f2"});
    CHECK(ontoVoid.apply(withVoid).code == ErrorCode::InvalidValue);
    CHECK(withVoid == voidBefore);

    Project withFixtures = buildingProject();
    FixtureSet set;
    set.id = "cf9";
    set.room = "r1";
    withFixtures.plan.floors[1].fixtures = {set};
    const Project fixturesBefore = withFixtures;
    CopyFloorCommand ontoFixtures("f1", 0, {"f2"});
    CHECK(ontoFixtures.apply(withFixtures).code == ErrorCode::InvalidValue);
    CHECK(withFixtures == fixturesBefore);
}

TEST_CASE("Copying onto existing floors keeps their ids and names", "[floor][copy]")
{
    Project p = buildingProject();
    AddFloorCommand add("Third");
    requireOk(add.apply(p));
    CopyFloorCommand c("f1", 1, {"f2", add.newFloorId()});
    requireOk(c.apply(p));
    requirePlanValid(p.plan);
    REQUIRE(c.targetFloorIds().size() == 3);
    REQUIRE(findFloor(p.plan, "f2")->walls.size() == 3);
    REQUIRE(findFloor(p.plan, add.newFloorId())->name == "Third");
}

TEST_CASE("Copying a floor refuses bad input and changes nothing", "[floor][copy]")
{
    Project p = buildingProject();
    const Project before = p;
    const auto refused = [&](CopyFloorCommand c, ErrorCode code) {
        REQUIRE(c.apply(p).code == code);
        REQUIRE(p == before);
    };
    refused(CopyFloorCommand("nope", 1), ErrorCode::NotFound);
    refused(CopyFloorCommand("f1", 0), ErrorCode::InvalidValue);
    refused(CopyFloorCommand("f1", 0, {"nope"}), ErrorCode::NotFound);
    refused(CopyFloorCommand("f1", 0, {"f1"}, true), ErrorCode::InvalidValue);
    refused(CopyFloorCommand("f1", 0, {"f2", "f2"}, true), ErrorCode::InvalidValue);
    refused(CopyFloorCommand("f1", kMaxCopiedFloors + 1), ErrorCode::InvalidValue);
}

TEST_CASE("Copying a plan with no stairs and no extras works the same way", "[floor][copy]")
{
    Project p = makeNewProject();
    p.plan = smallPlan();
    CopyFloorCommand c("f1", 2);
    requireOk(c.apply(p));
    requirePlanValid(p.plan);
    REQUIRE(p.plan.floors.size() == 3);
    REQUIRE(p.plan.floors[2].walls.size() == 1);
    REQUIRE(c.skippedStairs().empty());
}

TEST_CASE("Copying a floor copies its flats with fresh ids and the copied rooms and door", "[floor][copy][flats]")
{
    Project p = buildingProject();
    Floor& source = p.plan.floors[0];
    REQUIRE_FALSE(source.rooms.empty());
    REQUIRE_FALSE(source.openings.empty());
    source.flats.push_back(Flat{"fa1", "Flat A", {source.rooms[0].id}, source.openings[0].id});
    const Id oldRoom = source.rooms[0].id;
    const Id oldDoor = source.openings[0].id;

    CopyFloorCommand c("f1", 1);
    requireOk(c.apply(p));
    requirePlanValid(p.plan);
    const Floor& copy = *findFloor(p.plan, c.targetFloorIds().front());
    REQUIRE(copy.flats.size() == 1);
    const Flat& flat = copy.flats[0];
    CHECK(flat.id != "fa1");
    CHECK(flat.id.rfind("fa", 0) == 0);
    CHECK(flat.name == "Flat A");
    REQUIRE(flat.rooms.size() == 1);
    CHECK(flat.rooms[0] != oldRoom);
    CHECK(std::any_of(copy.rooms.begin(), copy.rooms.end(), [&](const Room& r) { return r.id == flat.rooms[0]; }));
    REQUIRE(flat.frontDoor);
    CHECK(*flat.frontDoor != oldDoor);
    CHECK(std::any_of(copy.openings.begin(), copy.openings.end(), [&](const Opening& o) { return o.id == *flat.frontDoor; }));
    REQUIRE(p.plan.floors[0].flats.size() == 1);
    CHECK(p.plan.floors[0].flats[0].id == "fa1");
    CHECK(p.plan.floors[0].flats[0].rooms == std::vector<Id>{oldRoom});

    Project q = buildingProject();
    q.plan.floors[0].flats.push_back(Flat{"fa1", "Flat A", {oldRoom}, oldDoor});
    const Project before = q;
    CopyFloorCommand again("f1", 1);
    requireOk(again.apply(q));
    again.undo(q);
    CHECK(q == before);
}

TEST_CASE("A copied stair keeps its top floor only when it is still above, and stair cores are not copied", "[floor][copy][stairs]")
{
    const auto withTop = [] {
        Project p = buildingProject();
        for (Stair& s : p.plan.floors[0].stairs) {
            if (!s.rise) s.toFloor = "f2";
        }
        Floor roof;
        roof.id = "f3";
        roof.name = "Floor 3";
        p.plan.floors.push_back(roof);
        StairCore core;
        core.id = "sk1";
        core.outline = {{6.0, 0.0}, {9.0, 0.0}, {9.0, 3.0}, {6.0, 3.0}};
        core.fromFloor = "f1";
        core.toFloor = "f2";
        p.plan.stairCores.push_back(core);
        return p;
    };

    SECTION("a new floor under the top floor keeps it")
    {
        Project p = withTop();
        CopyFloorCommand c("f1", 1);
        requireOk(c.apply(p));
        const Floor& copy = *findFloor(p.plan, c.targetFloorIds().front());
        const auto it = std::find_if(copy.stairs.begin(), copy.stairs.end(), [](const Stair& s) { return !s.rise; });
        REQUIRE(it != copy.stairs.end());
        CHECK(it->toFloor == std::optional<Id>("f2"));
        for (const SkippedStair& skipped : c.skippedStairs()) CHECK_FALSE(skipped.toFloorCleared);
        CHECK(p.plan.stairCores.size() == 1);
    }
    SECTION("a floor that is not above it clears it and says so")
    {
        Project p = withTop();
        CopyFloorCommand c("f1", 0, {"f2"}, true);
        requireOk(c.apply(p));
        const Floor& copy = *findFloor(p.plan, "f2");
        const auto it = std::find_if(copy.stairs.begin(), copy.stairs.end(), [](const Stair& s) { return !s.rise; });
        REQUIRE(it != copy.stairs.end());
        CHECK_FALSE(it->toFloor);
        const auto cleared = std::find_if(c.skippedStairs().begin(), c.skippedStairs().end(), [](const SkippedStair& s) { return s.toFloorCleared; });
        REQUIRE(cleared != c.skippedStairs().end());
        CHECK(cleared->floor == "f2");
        CHECK(cleared->stair == "s1");
        CHECK(p.plan.stairCores.size() == 1);
        CHECK(p.plan.floors[0].stairs[0].toFloor == std::optional<Id>("f2"));
    }
}

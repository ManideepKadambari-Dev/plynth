#include "PlanToolsFixtures.h"
#include "TestSupport.h"

#include <plynth/core/CommandStack.h>
#include <plynth/core/Selection.h>
#include <plynth/core/commands/SelectionCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <memory>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
using Catch::Matchers::WithinAbs;

namespace {

// A 5 by 4 room r1 with a window on the top wall w11, a window on the right wall w12, a window and a plain cutout
// on the bottom wall w13 and a door on the left wall w14, and a second room r2 on a second floor with a window.
// With north 0 the walls face north, east, south and west in that order.
Project houseProject()
{
    Project p = roomProject();
    Floor& f = p.plan.floors[0];
    addOpeningTo(f, "o1", "w11", 2.5, OpeningType::Window, 1.2, 1.2, 0.9);
    addOpeningTo(f, "o2", "w12", 2.0, OpeningType::Window, 1.2, 1.2, 0.9);
    addOpeningTo(f, "o3", "w13", 2.5, OpeningType::Window, 1.2, 1.2, 0.9);
    addOpeningTo(f, "o4", "w14", 2.0, OpeningType::Door, 0.9, 2.1, 0.0);
    addOpeningTo(f, "o5", "w13", 4.2, OpeningType::Plain, 0.6, 1.0, 0.5);
    f.openings[2].frame = "window_a";
    Item sofa;
    sofa.id = "i1";
    sofa.asset = "sofa_a";
    sofa.room = "r1";
    sofa.x = 2.0;
    sofa.y = 2.0;
    sofa.size = {2.0, 0.9, 0.85};
    Item table = sofa;
    table.id = "i2";
    table.asset = "table_a";
    table.x = 3.5;
    table.size = {1.0, 0.6, 0.4};
    f.items = {sofa, table};

    Floor upper;
    upper.id = "f2";
    upper.name = "Upper";
    addRectangle(upper, 2, 0.0, 0.0, 4.0, 3.0, 0.2);
    Room r2;
    r2.id = "r2";
    r2.type = "office";
    r2.walls = {"w21", "w22", "w23", "w24"};
    upper.rooms.push_back(r2);
    addOpeningTo(upper, "o6", "w21", 2.0, OpeningType::Window, 1.0, 1.0, 0.9);
    p.plan.floors.push_back(upper);
    return p;
}

std::vector<Id> idsOf(const PartSelection& s)
{
    std::vector<Id> out;
    for (const PartRef& part : s.parts) out.push_back(part.id);
    return out;
}

PartFilter openings()
{
    PartFilter f;
    f.kind = SelectKind::Opening;
    return f;
}

}

TEST_CASE("compass bearings follow the project north", "[core][selection]") {
    CHECK_THAT(compassBearing({0.0, -1.0}, 0.0), WithinAbs(0.0, 1e-9));
    CHECK_THAT(compassBearing({1.0, 0.0}, 0.0), WithinAbs(90.0, 1e-9));
    CHECK_THAT(compassBearing({0.0, 1.0}, 0.0), WithinAbs(180.0, 1e-9));
    CHECK_THAT(compassBearing({-1.0, 0.0}, 0.0), WithinAbs(270.0, 1e-9));
    // With north 90 the right edge of the plan is north.
    CHECK_THAT(compassBearing({1.0, 0.0}, 90.0), WithinAbs(0.0, 1e-9));
    CHECK_THAT(compassBearing({0.0, -1.0}, 90.0), WithinAbs(270.0, 1e-9));
    CHECK_THAT(compassBearing({0.0, -1.0}, 359.0), WithinAbs(1.0, 1e-9));
    for (const Compass side : {Compass::North, Compass::NorthEast, Compass::East, Compass::SouthEast, Compass::South,
                               Compass::SouthWest, Compass::West, Compass::NorthWest}) {
        INFO(compassName(side));
        CHECK(compassFromName(compassName(side)) == side);
    }
    CHECK_FALSE(compassFromName("up").has_value());
}

TEST_CASE("a cardinal side takes 45 degrees each way and an intercardinal side 22.5", "[core][selection]") {
    CHECK(bearingOnSide(0.0, Compass::North));
    CHECK(bearingOnSide(44.0, Compass::North));
    CHECK(bearingOnSide(45.0, Compass::North));
    CHECK(bearingOnSide(45.0, Compass::East));
    CHECK_FALSE(bearingOnSide(46.0, Compass::North));
    CHECK(bearingOnSide(350.0, Compass::North));
    CHECK(bearingOnSide(180.0, Compass::South));
    CHECK(bearingOnSide(30.0, Compass::NorthEast));
    CHECK(bearingOnSide(22.5, Compass::NorthEast));
    CHECK_FALSE(bearingOnSide(22.4, Compass::NorthEast));
    CHECK(bearingOnSide(316.0, Compass::NorthWest));
    CHECK_FALSE(bearingOnSide(90.0, Compass::NorthEast));
}

TEST_CASE("a wall faces outward only when one side has a room and the other does not", "[core][selection]") {
    const Project p = houseProject();
    const Floor& f = p.plan.floors[0];
    CHECK_THAT(*wallOutwardBearing(f, *findWall(f, "w11"), 0.0), WithinAbs(0.0, 1e-6));
    CHECK_THAT(*wallOutwardBearing(f, *findWall(f, "w12"), 0.0), WithinAbs(90.0, 1e-6));
    CHECK_THAT(*wallOutwardBearing(f, *findWall(f, "w13"), 0.0), WithinAbs(180.0, 1e-6));
    CHECK_THAT(*wallOutwardBearing(f, *findWall(f, "w14"), 0.0), WithinAbs(270.0, 1e-6));
    CHECK_THAT(*wallOutwardBearing(f, *findWall(f, "w13"), 90.0), WithinAbs(90.0, 1e-6));

    Project split = splitHouseProject();
    Room left;
    left.id = "r1";
    left.walls = {"w1", "w7", "w5", "w6"};
    Room right;
    right.id = "r2";
    right.walls = {"w2", "w3", "w4", "w7"};
    split.plan.floors[0].rooms = {left, right};
    const Floor& s = split.plan.floors[0];
    CHECK_FALSE(wallOutwardBearing(s, *findWall(s, "w7"), 0.0).has_value()); // between two areas
    CHECK(wallOutwardBearing(s, *findWall(s, "w1"), 0.0).has_value());
}

TEST_CASE("openings are selected by the side of the house", "[core][selection]") {
    Project p = houseProject();
    PartFilter filter = openings();
    filter.side = Compass::South;
    CHECK(idsOf(selectParts(p, filter)) == std::vector<Id>{"o3", "o5"});
    filter.side = Compass::North;
    CHECK(idsOf(selectParts(p, filter)) == std::vector<Id>{"o1", "o6"});
    filter.side = Compass::NorthEast;
    CHECK(selectParts(p, filter).parts.empty());

    // Turn the plan: with north at 90 degrees the right wall faces north and the bottom wall faces east.
    p.settings.lighting.sun.north = 90.0;
    filter.side = Compass::North;
    CHECK(idsOf(selectParts(p, filter)) == std::vector<Id>{"o2"});
    filter.side = Compass::East;
    CHECK(idsOf(selectParts(p, filter)) == std::vector<Id>{"o3", "o5"});
}

TEST_CASE("selecting by type, floor, room, asset and id", "[core][selection]") {
    const Project p = houseProject();
    PartFilter filter = openings();
    filter.type = "window";
    CHECK(idsOf(selectParts(p, filter)) == std::vector<Id>{"o1", "o2", "o3", "o6"});
    filter.floor = "f1";
    CHECK(idsOf(selectParts(p, filter)) == std::vector<Id>{"o1", "o2", "o3"});
    filter.room = "r2";
    CHECK(selectParts(p, filter).parts.empty());
    filter.room = "r1";
    filter.floor.reset();
    CHECK(idsOf(selectParts(p, filter)) == std::vector<Id>{"o1", "o2", "o3"});
    filter.type = "door";
    CHECK(idsOf(selectParts(p, filter)) == std::vector<Id>{"o4"});
    filter.type.reset();
    filter.asset = "window_a";
    CHECK(idsOf(selectParts(p, filter)) == std::vector<Id>{"o3"});
    filter.asset.reset();
    filter.ids = {"o5", "o1"};
    CHECK(idsOf(selectParts(p, filter)) == std::vector<Id>{"o1", "o5"});

    PartFilter walls;
    walls.kind = SelectKind::Wall;
    walls.room = "r2";
    CHECK(idsOf(selectParts(p, walls)) == std::vector<Id>{"w21", "w22", "w23", "w24"});
    walls.room.reset();
    walls.side = Compass::West;
    CHECK(idsOf(selectParts(p, walls)) == std::vector<Id>{"w14", "w24"});

    PartFilter items;
    items.kind = SelectKind::Item;
    items.room = "r1";
    CHECK(idsOf(selectParts(p, items)) == std::vector<Id>{"i1", "i2"});
    items.asset = "table_a";
    CHECK(idsOf(selectParts(p, items)) == std::vector<Id>{"i2"});

    PartFilter rooms;
    rooms.kind = SelectKind::Room;
    rooms.type = "office";
    CHECK(idsOf(selectParts(p, rooms)) == std::vector<Id>{"r2"});
    rooms.type.reset();
    CHECK(idsOf(selectParts(p, rooms)) == std::vector<Id>{"r1", "r2"});
}

TEST_CASE("a filter that does not fit the kind or names something unknown is refused", "[core][selection]") {
    const Project p = houseProject();
    PartFilter items;
    items.kind = SelectKind::Item;
    items.side = Compass::North;
    CHECK(selectParts(p, items).status.code == ErrorCode::InvalidValue);
    items.side.reset();
    items.type = "door";
    CHECK(selectParts(p, items).status.code == ErrorCode::InvalidValue);

    PartFilter walls;
    walls.kind = SelectKind::Wall;
    walls.asset = "x";
    CHECK(selectParts(p, walls).status.code == ErrorCode::InvalidValue);

    PartFilter rooms;
    rooms.kind = SelectKind::Room;
    rooms.side = Compass::South;
    CHECK(selectParts(p, rooms).status.code == ErrorCode::InvalidValue);

    PartFilter filter = openings();
    filter.floor = "f9";
    CHECK(selectParts(p, filter).status.code == ErrorCode::NotFound);
    filter.floor.reset();
    filter.room = "r9";
    CHECK(selectParts(p, filter).status.code == ErrorCode::NotFound);
    filter.room.reset();
    filter.type = "gate";
    CHECK(selectParts(p, filter).status.code == ErrorCode::InvalidValue);
    filter.type.reset();
    filter.ids = {"o99"};
    CHECK(selectParts(p, filter).status.code == ErrorCode::NotFound);
}

TEST_CASE("checkPartChange accepts what a kind takes and names what it does not", "[core][selection]") {
    PartChange none;
    CHECK(changeIsEmpty(none));
    CHECK(checkPartChange(SelectKind::Wall, none).code == ErrorCode::InvalidValue);

    PartChange size;
    size.width = 1.5;
    CHECK(checkPartChange(SelectKind::Opening, size).ok());
    const Status refused = checkPartChange(SelectKind::Wall, size);
    CHECK(refused.code == ErrorCode::InvalidValue);
    CHECK(refused.message.find("width") != std::string::npos);

    PartChange material;
    material.materialInside = "plaster";
    CHECK(checkPartChange(SelectKind::Wall, material).ok());
    CHECK_FALSE(checkPartChange(SelectKind::Room, material).ok());

    PartChange both;
    both.height = 2.0;
    both.clearHeight = true;
    CHECK_FALSE(checkPartChange(SelectKind::Wall, both).ok());
}

TEST_CASE("BulkChangeCommand resizes every window on a side as one undo step", "[core][selection][commands]") {
    Project p = houseProject();
    PartFilter filter = openings();
    filter.type = "window";
    filter.floor = "f1";
    const PartSelection selection = selectParts(p, filter);
    REQUIRE(selection.parts.size() == 3);

    PartChange change;
    change.width = 1.4;
    change.sill = 1.0;
    change.type = "window";

    const Project before = p;
    CommandStack stack;
    requireOk(stack.push(std::make_unique<BulkChangeCommand>(SelectKind::Opening, selection.parts, change), p));
    CHECK(stack.count() == 1);
    for (const char* id : {"o1", "o2", "o3"}) {
        const Opening& o = *findOpening(p.plan.floors[0], id);
        CHECK_THAT(o.width, WithinAbs(1.4, 1e-9));
        CHECK_THAT(o.sill, WithinAbs(1.0, 1e-9));
        CHECK_THAT(o.offset, WithinAbs(id == std::string("o2") ? 2.0 : 2.5, 1e-9));
    }
    CHECK_THAT(findOpening(p.plan.floors[0], "o4")->width, WithinAbs(0.9, 1e-9)); // not selected
    requirePlanValid(p.plan);
    const Project after = p;

    stack.undo(p);
    CHECK(p == before);
    requireOk(stack.redo(p));
    CHECK(p == after);
}

TEST_CASE("BulkChangeCommand changes the type and asset of openings", "[core][selection][commands]") {
    Project p = houseProject();
    PartChange change;
    change.type = "door";
    change.shape = "rectangle";
    change.asset = "door_b";
    BulkChangeCommand cmd(SelectKind::Opening, {{"o1", "f1"}, {"o3", "f1"}}, change);
    requireOk(cmd.apply(p));
    for (const char* id : {"o1", "o3"}) {
        const Opening& o = *findOpening(p.plan.floors[0], id);
        CHECK(o.type == OpeningType::Door);
        CHECK(o.frame == "door_b");
    }
    PartChange clear;
    clear.asset = "";
    BulkChangeCommand clearing(SelectKind::Opening, {{"o1", "f1"}}, clear);
    requireOk(clearing.apply(p));
    CHECK_FALSE(findOpening(p.plan.floors[0], "o1")->frame.has_value());
    CHECK(findOpening(p.plan.floors[0], "o1")->autoFrame);
}

TEST_CASE("BulkChangeCommand changes walls, items and rooms through their own commands", "[core][selection][commands]") {
    Project p = houseProject();
    PartChange walls;
    walls.thickness = 0.3;
    walls.materialOutside = "brick";
    BulkChangeCommand wallCmd(SelectKind::Wall, {{"w11", "f1"}, {"w12", "f1"}}, walls);
    requireOk(wallCmd.apply(p));
    CHECK_THAT(findWall(p.plan.floors[0], "w11")->thickness, WithinAbs(0.3, 1e-9));
    CHECK(findWall(p.plan.floors[0], "w12")->materialOutside == "brick");
    CHECK(wallCmd.changes() != 0);
    CHECK(wallCmd.floorId() == "f1");
    wallCmd.undo(p);
    CHECK_THAT(findWall(p.plan.floors[0], "w11")->thickness, WithinAbs(0.2, 1e-9));
    CHECK_FALSE(findWall(p.plan.floors[0], "w12")->materialOutside.has_value());

    PartChange swap;
    swap.asset = "sofa_b";
    swap.assetSize = ItemSize{1.8, 0.8, 0.8};
    BulkChangeCommand itemCmd(SelectKind::Item, {{"i1", "f1"}}, swap);
    requireOk(itemCmd.apply(p));
    CHECK(findItem(p.plan.floors[0], "i1")->asset == "sofa_b");
    CHECK_THAT(findItem(p.plan.floors[0], "i1")->size.width, WithinAbs(1.8, 1e-9));

    PartChange room;
    room.type = "living";
    room.floorMaterial = "oak_planks";
    BulkChangeCommand roomCmd(SelectKind::Room, {{"r1", "f1"}, {"r2", "f2"}}, room);
    requireOk(roomCmd.apply(p));
    CHECK(p.plan.floors[0].rooms[0].type == "living");
    CHECK(p.plan.floors[1].rooms[0].floorMaterial == "oak_planks");
    CHECK(roomCmd.floorId().empty()); // two floors
}

TEST_CASE("BulkChangeCommand stops at the first refused part and leaves everything as it was", "[core][selection][commands]") {
    Project p = houseProject();
    const Project before = p;

    PartChange wide;
    wide.width = 4.9; // fits no wall of the upper floor and is wider than the window room on w12
    BulkChangeCommand tooWide(SelectKind::Opening, {{"o1", "f1"}, {"o6", "f2"}}, wide);
    CHECK(tooWide.apply(p).code == ErrorCode::InvalidValue);
    CHECK(p == before);

    BulkChangeCommand none(SelectKind::Opening, {}, wide);
    CHECK(none.apply(p).code == ErrorCode::InvalidValue);

    PartChange wrongKind;
    wrongKind.thickness = 0.3;
    BulkChangeCommand mismatch(SelectKind::Opening, {{"o1", "f1"}}, wrongKind);
    CHECK(mismatch.apply(p).code == ErrorCode::InvalidValue);

    PartChange noSize;
    noSize.asset = "sofa_b";
    BulkChangeCommand unmeasured(SelectKind::Item, {{"i1", "f1"}}, noSize);
    CHECK(unmeasured.apply(p).code == ErrorCode::InvalidValue);

    PartChange ghost;
    ghost.width = 1.0;
    BulkChangeCommand missing(SelectKind::Opening, {{"o1", "f1"}, {"o99", "f1"}}, ghost);
    CHECK(missing.apply(p).code == ErrorCode::NotFound);
    CHECK(p == before);
}

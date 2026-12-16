#include "ObjectFixtures.h"

#include <plynth/core/DisplayNames.h>

#include <catch2/catch_test_macros.hpp>

using namespace plynth;
using namespace plynth::test;

TEST_CASE("words from an id", "[core][names]") {
    REQUIRE(wordsFromId("oak_planks") == "Oak planks");
    REQUIRE(wordsFromId("white-paint") == "White paint");
    REQUIRE(wordsFromId("Sofa") == "Sofa");
}

TEST_CASE("without a catalog a material and an asset show words from the id", "[core][names]") {
    REQUIRE(materialDisplayName(nullptr, "oak_planks") == "Oak planks");
    REQUIRE(assetDisplayName(nullptr, "desk_lamp") == "Desk lamp");
}

TEST_CASE("a floor shows its name, or its place when the name is empty", "[core][names]") {
    Project p = objectsProject();
    addSecondFloor(p);
    REQUIRE(floorDisplayName(p.plan, p.plan.floors[1]) == "Upstairs");
    p.plan.floors[0].name.clear();
    p.plan.floors[1].name.clear();
    REQUIRE(floorDisplayName(p.plan, p.plan.floors[0]) == "Floor 1");
    REQUIRE(floorDisplayName(p.plan, p.plan.floors[1]) == "Floor 2");
}

TEST_CASE("rooms of the same name get a number from the second one", "[core][names]") {
    Project p = objectsProject();
    Floor& f = p.plan.floors[0];
    Room third;
    third.id = "r3";
    f.rooms.push_back(third);
    REQUIRE(roomDisplayName(f, f.rooms[0]) == "Bedroom");
    REQUIRE(roomDisplayName(f, f.rooms[1]) == "Bedroom 2");
    REQUIRE(roomDisplayName(f, f.rooms[2]) == "Room");
    Room stranger;
    stranger.id = "r9";
    stranger.type = "bedroom";
    REQUIRE(roomDisplayName(f, stranger) == "Bedroom");
}

#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/UnrealLink.h>

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace plynth;
using namespace plynth::test;

namespace {

// Sets the thickness of the named walls of the floor.
void thin(Floor& floor, std::initializer_list<std::pair<const char*, double>> walls)
{
    for (const auto& [id, thickness] : walls) {
        for (Wall& wall : floor.walls) {
            if (wall.id == id) wall.thickness = thickness;
        }
    }
}

}

TEST_CASE("a plan with no thin walls has no Lumen notes", "[core][link][unreal]")
{
    Project project = squareProjectWithWalls();
    CHECK(unrealLumenNotes(project.plan).empty());
    thin(project.plan.floors[0], {{"w1", kUnrealMinLumenWallThickness}});
    CHECK(unrealLumenNotes(project.plan).empty());
}

TEST_CASE("one floor with thin walls gets one sentence naming them and the thinnest", "[core][link][unreal]")
{
    Project project = squareProjectWithWalls();
    thin(project.plan.floors[0], {{"w2", 0.06}, {"w3", 0.08}});
    const std::vector<std::string> notes = unrealLumenNotes(project.plan);
    REQUIRE(notes.size() == 1);
    CHECK(notes[0] == "Floor 1 has 2 walls thinner than 0.10 m (w2, w3, thinnest 0.06 m): light may leak through them in "
                      "Unreal Engine. Make them at least 0.10 m thick.");
}

TEST_CASE("one thin wall is said in the singular", "[core][link][unreal]")
{
    Project project = squareProjectWithWalls();
    thin(project.plan.floors[0], {{"w4", 0.05}});
    const std::vector<std::string> notes = unrealLumenNotes(project.plan);
    REQUIRE(notes.size() == 1);
    CHECK(notes[0] == "Floor 1 has 1 wall thinner than 0.10 m (w4, thinnest 0.05 m): light may leak through it in Unreal "
                      "Engine. Make it at least 0.10 m thick.");
}

TEST_CASE("each floor with thin walls has its own sentence", "[core][link][unreal]")
{
    Project project = squareProjectWithWalls();
    Floor upper = squareFloorWithWalls();
    upper.id = "f2";
    upper.name = "Floor 2";
    project.plan.floors.push_back(upper);
    thin(project.plan.floors[0], {{"w1", 0.07}});
    thin(project.plan.floors[1], {{"w3", 0.04}});
    const std::vector<std::string> notes = unrealLumenNotes(project.plan);
    REQUIRE(notes.size() == 2);
    CHECK(notes[0].rfind("Floor 1 has 1 wall thinner", 0) == 0);
    CHECK(notes[1].rfind("Floor 2 has 1 wall thinner", 0) == 0);
    CHECK(notes[1].find("(w3, thinnest 0.04 m)") != std::string::npos);
}

TEST_CASE("more than five thin walls name five and count the rest", "[core][link][unreal]")
{
    Project project = squareProjectWithWalls();
    Floor& floor = project.plan.floors[0];
    for (int i = 5; i <= 7; ++i) {
        Wall wall = floor.walls[0];
        wall.id = "w" + std::to_string(i);
        floor.walls.push_back(wall);
    }
    for (Wall& wall : floor.walls) wall.thickness = 0.09;
    thin(floor, {{"w6", 0.03}});
    const std::vector<std::string> notes = unrealLumenNotes(project.plan);
    REQUIRE(notes.size() == 1);
    CHECK(notes[0] == "Floor 1 has 7 walls thinner than 0.10 m (w1, w2, w3, w4, w5 and 2 more, thinnest 0.03 m): light "
                      "may leak through them in Unreal Engine. Make them at least 0.10 m thick.");
}

TEST_CASE("walls that are not solid are left out of the Lumen notes", "[core][link][unreal]")
{
    Project project = squareProjectWithWalls();
    thin(project.plan.floors[0], {{"w1", 0.02}});
    project.plan.floors[0].walls[0].kind = WallKind::Curtain;
    CHECK(unrealLumenNotes(project.plan).empty());
}

TEST_CASE("a slab thinner than 0.10 m gets its own sentence after the floor's walls", "[core][link][unreal]")
{
    Project project = squareProjectWithWalls();
    project.plan.floors[0].slabThickness = kUnrealMinLumenWallThickness;
    CHECK(unrealLumenNotes(project.plan).empty());
    project.plan.floors[0].slabThickness = 0.06;
    std::vector<std::string> notes = unrealLumenNotes(project.plan);
    REQUIRE(notes.size() == 1);
    CHECK(notes[0] == "Floor 1 has a slab 0.06 m thick above it, thinner than 0.10 m: light may leak through it in Unreal "
                      "Engine. Make it at least 0.10 m thick.");
    thin(project.plan.floors[0], {{"w2", 0.08}});
    notes = unrealLumenNotes(project.plan);
    REQUIRE(notes.size() == 2);
    CHECK(notes[0].rfind("Floor 1 has 1 wall thinner", 0) == 0);
    CHECK(notes[1].rfind("Floor 1 has a slab 0.06 m thick", 0) == 0);
}

TEST_CASE("each floor with a thin slab has its own sentence", "[core][link][unreal]")
{
    Project project = squareProjectWithWalls();
    Floor upper = squareFloorWithWalls();
    upper.id = "f2";
    upper.name = "Floor 2";
    upper.slabThickness = 0.05;
    project.plan.floors.push_back(upper);
    const std::vector<std::string> notes = unrealLumenNotes(project.plan);
    REQUIRE(notes.size() == 1);
    CHECK(notes[0].rfind("Floor 2 has a slab 0.05 m thick", 0) == 0);
}

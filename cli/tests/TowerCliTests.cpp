#include "SampleProject.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <numbers>
#include <string>

using namespace plynth::cli;
using namespace plynth::cli::testing;
using Catch::Matchers::WithinAbs;

TEST_CASE("tower add makes curved walls and a room on every floor of its range", "[cli][tower]") {
    const Sample sample("tower-add");
    REQUIRE(sample.run({"floor", "add", "--name", "Upper"}).exitCode == kExitOk);
    REQUIRE(sample.run({"floor", "add", "--name", "Top"}).exitCode == kExitOk);
    const auto outcome = sample.run({"tower", "add", "--centre", "6,5", "--radius", "3", "--thickness", "0.3", "--arcs",
                                     "6", "--to-floor", "f2"});
    REQUIRE(outcome.exitCode == kExitOk);
    const auto& tower = outcome.answer.at("result");
    CHECK(tower.at("radius") == 3.0);
    CHECK(tower.at("arcs") == 6);
    CHECK(tower.at("from_floor") == "f1");
    CHECK(tower.at("to_floor") == "f2");
    const auto& floors = tower.at("floors");
    REQUIRE(floors.size() == 2);
    for (const auto& floor : floors) {
        CHECK(floor.at("points").size() == 6);
        REQUIRE(floor.at("walls").size() == 6);
        for (const auto& wall : floor.at("walls")) {
            CHECK_THAT(wall.at("radius").get<double>(), WithinAbs(3.0, 1e-9));
            CHECK_THAT(wall.at("length").get<double>(), WithinAbs(std::numbers::pi, 1e-6));
        }
        CHECK(floor.at("room").at("closed") == true);
        CHECK_THAT(floor.at("room").at("area").get<double>(), WithinAbs(std::numbers::pi * 2.85 * 2.85, 0.3));
    }

    const auto rooms = sample.run({"room", "list", "--floor", "f3"});
    REQUIRE(rooms.exitCode == kExitOk);
    CHECK(rooms.answer.at("result").at("rooms").empty());
}

TEST_CASE("tower add takes every floor by default and an opening fits on its curve", "[cli][tower][curve]") {
    const Sample sample("tower-default");
    REQUIRE(sample.run({"floor", "add", "--name", "Upper"}).exitCode == kExitOk);
    const auto outcome = sample.run({"tower", "add", "--centre", "4,4", "--radius", "2.5"});
    REQUIRE(outcome.exitCode == kExitOk);
    const auto& tower = outcome.answer.at("result");
    CHECK(tower.at("arcs") == 4);
    CHECK(tower.at("thickness") == 0.2);
    REQUIRE(tower.at("floors").size() == 2);
    const std::string wall = tower.at("floors").at(0).at("walls").at(1).at("id").get<std::string>();
    const auto window = sample.run({"opening", "add", "--wall", wall, "--type", "window", "--offset", "1.9", "--width",
                                    "0.9", "--height", "1.2", "--sill", "0.9"});
    REQUIRE(window.exitCode == kExitOk);
    CHECK(window.answer.at("result").at("fits") == true);
}

TEST_CASE("tower add refuses bad values and leaves the plan unchanged", "[cli][tower]") {
    const Sample sample("tower-refused");
    const auto before = readFile(sample.folder / "plan.json");
    const auto small = sample.run({"tower", "add", "--centre", "4,4", "--radius", "0.2"});
    CHECK(small.exitCode == kExitFailed);
    CHECK(errorCode(small) == "invalid_value");
    const auto thick = sample.run({"tower", "add", "--centre", "4,4", "--radius", "2", "--thickness", "2"});
    CHECK(thick.exitCode == kExitFailed);
    const auto arcs = sample.run({"tower", "add", "--centre", "4,4", "--radius", "2", "--arcs", "1"});
    CHECK(arcs.exitCode == kExitFailed);
    const auto floor = sample.run({"tower", "add", "--centre", "4,4", "--radius", "2", "--to-floor", "f9"});
    CHECK(floor.exitCode == kExitFailed);
    CHECK(errorCode(floor) == "not_found");
    const auto centre = sample.run({"tower", "add", "--centre", "four", "--radius", "2"});
    CHECK(centre.exitCode == kExitBadArguments);
    CHECK(sample.run({"tower", "add", "--radius", "2"}).exitCode == kExitBadArguments);
    CHECK(readFile(sample.folder / "plan.json") == before);
}

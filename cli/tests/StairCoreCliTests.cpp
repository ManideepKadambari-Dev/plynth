#include "SampleProject.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;

namespace {

// A sample with a second floor, so a core can run through both.
void twoFloors(const Sample& sample) {
    sample.drawRoomSquare();
    REQUIRE(sample.run({"floor", "add", "--name", "Upstairs"}).exitCode == kExitOk);
}

}

TEST_CASE("stair-core add makes a core with the defaults and saves it", "[cli][stair_cores]") {
    Sample sample("core-add");
    twoFloors(sample);
    const auto added = sample.run({"stair-core", "add", "--rect", "6,3,3,3"});
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("command") == "stair-core add");
    const auto& core = added.answer.at("result");
    CHECK(core.at("id") == "sk1");
    CHECK(core.at("from_floor") == "f1");
    CHECK(core.at("to_floor") == "f2");
    CHECK(core.at("floors") == 2);
    CHECK(core.at("door_edge") == 2);
    CHECK(core.at("outline").size() == 4);
    CHECK_THAT(core.at("thickness").get<double>(), WithinAbs(0.2, 1e-9));
    CHECK_THAT(core.at("shaft_area").get<double>(), WithinAbs(7.84, 1e-9));
    CHECK(core.at("material").is_null());
    CHECK(core.at("problems").empty());

    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    const auto& saved = plan.at("stair_cores");
    REQUIRE(saved.size() == 1);
    CHECK(saved.at(0).at("from_floor") == "f1");
    CHECK(saved.at(0).at("door_edge") == 2);
}

TEST_CASE("a plan without cores has no stair_cores in its file", "[cli][stair_cores]") {
    Sample sample("core-none");
    twoFloors(sample);
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK_FALSE(plan.contains("stair_cores"));
    const auto listed = sample.run({"stair-core", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("result").at("stair_cores").empty());
}

TEST_CASE("stair-core add takes a polygon, a door side and sizes", "[cli][stair_cores]") {
    Sample sample("core-options");
    twoFloors(sample);
    const auto added = sample.run({"stair-core", "add", "--points", "6,3 9,3 9,6 6,6", "--door", "west", "--door-width", "1",
                                   "--thickness", "0.3", "--from-floor", "f2", "--to-floor", "f2"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& core = added.answer.at("result");
    CHECK(core.at("door_edge") == 3);
    CHECK(core.at("floors") == 1);
    CHECK_THAT(core.at("door_width").get<double>(), WithinAbs(1.0, 1e-9));
    CHECK_THAT(core.at("thickness").get<double>(), WithinAbs(0.3, 1e-9));
}

TEST_CASE("stair-core add refuses what does not fit", "[cli][stair_cores]") {
    Sample sample("core-refused");
    twoFloors(sample);
    CHECK(sample.run({"stair-core", "add"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"stair-core", "add", "--rect", "1,2,3"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"stair-core", "add", "--rect", "6,3,3,3", "--points", "0,0 1,0 1,1"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"stair-core", "add", "--rect", "6,3,3,3", "--door", "up"}).exitCode == kExitBadArguments);
    const auto floor = sample.run({"stair-core", "add", "--rect", "6,3,3,3", "--to-floor", "f9"});
    CHECK(floor.exitCode == kExitFailed);
    CHECK(errorCode(floor) == "not_found");
    const auto order = sample.run({"stair-core", "add", "--rect", "6,3,3,3", "--from-floor", "f2", "--to-floor", "f1"});
    CHECK(order.exitCode == kExitFailed);
    CHECK(errorCode(order) == "invalid_value");
    const auto thick = sample.run({"stair-core", "add", "--rect", "6,3,3,3", "--thickness", "2"});
    CHECK(errorCode(thick) == "invalid_value");
}

TEST_CASE("stair-core set changes the given values and remove takes the core out", "[cli][stair_cores]") {
    Sample sample("core-set");
    twoFloors(sample);
    REQUIRE(sample.run({"stair-core", "add", "--rect", "6,3,3,3"}).exitCode == kExitOk);
    CHECK(sample.run({"stair-core", "set", "sk1"}).exitCode == kExitBadArguments);
    const auto set = sample.run({"stair-core", "set", "sk1", "--door", "north", "--to-floor", "f1"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("door_edge") == 0);
    CHECK(set.answer.at("result").at("to_floor") == "f1");
    CHECK(set.answer.at("result").at("from_floor") == "f1");
    const auto unknown = sample.run({"stair-core", "set", "sk9", "--door", "north"});
    CHECK(errorCode(unknown) == "not_found");

    const auto listed = sample.run({"stair-core", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("result").at("stair_cores").size() == 1);

    const auto removed = sample.run({"stair-core", "remove", "sk1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "sk1");
    CHECK(errorCode(sample.run({"stair-core", "remove", "sk1"})) == "not_found");
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK_FALSE(plan.contains("stair_cores"));
}

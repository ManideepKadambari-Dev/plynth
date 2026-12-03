#include "SampleProject.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;

namespace {

// A sample whose first floor f1 has the 4 m square of walls, with a basement f2 under it (ceiling 2.6, so a rise
// of 2.8) and f1 set as the ground floor.
void makeBasement(const Sample& sample) {
    sample.drawSquare();
    REQUIRE(sample.run({"floor", "add", "--below", "f1", "--name", "Basement", "--ceiling-height", "2.6"}).exitCode ==
            kExitOk);
    REQUIRE(sample.run({"floor", "ground", "f1"}).exitCode == kExitOk);
}

// The codes in a list of problems.
std::vector<std::string> codesOf(const nlohmann::json& problems) {
    std::vector<std::string> codes;
    for (const auto& problem : problems) {
        codes.push_back(problem.at("code").get<std::string>());
    }
    return codes;
}

}

TEST_CASE("lightwell add makes a light well on a basement and saves it", "[cli][belowground]") {
    Sample sample("lightwell-add");
    makeBasement(sample);
    const auto added = sample.run({"lightwell", "add", "--floor", "f2", "--rect", "6,1,2,2"});
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("command") == "lightwell add");
    const auto& well = added.answer.at("result");
    CHECK(well.at("id") == "lw1");
    CHECK(well.at("floor") == "f2");
    CHECK(well.at("depth").is_null());
    CHECK(well.at("grating") == false);
    CHECK(well.at("material").is_null());
    CHECK(well.at("built") == true);
    CHECK_THAT(well.at("wall_thickness").get<double>(), WithinAbs(0.2, 1e-9));
    CHECK_THAT(well.at("bottom").get<double>(), WithinAbs(-2.8, 1e-9));
    CHECK(well.at("outline").size() == 4);
    CHECK(readFile(sample.folder / "plan.json").find("light_wells") != std::string::npos);

    const auto listed = sample.run({"lightwell", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("result").at("light_wells").size() == 1);
    CHECK(sample.run({"lightwell", "list", "--floor", "f1"}).answer.at("result").at("light_wells").empty());
}

TEST_CASE("lightwell add with points, depth and grating", "[cli][belowground]") {
    Sample sample("lightwell-points");
    makeBasement(sample);
    const auto added = sample.run({"lightwell", "add", "--floor", "f2", "--points", "6,1 8,1 8,3 6,3", "--depth", "1.5",
                                   "--grating", "on", "--wall-thickness", "0.3"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& well = added.answer.at("result");
    CHECK_THAT(well.at("depth").get<double>(), WithinAbs(1.5, 1e-9));
    CHECK_THAT(well.at("bottom").get<double>(), WithinAbs(-1.5, 1e-9));
    CHECK(well.at("grating") == true);
    CHECK_THAT(well.at("wall_thickness").get<double>(), WithinAbs(0.3, 1e-9));
}

TEST_CASE("a light well on a floor that is not below ground is left out and says why", "[cli][belowground]") {
    Sample sample("lightwell-ground");
    makeBasement(sample);
    const auto added = sample.run({"lightwell", "add", "--floor", "f1", "--rect", "6,1,2,2"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& well = added.answer.at("result");
    CHECK(well.at("built") == false);
    const std::vector<std::string> codes = codesOf(well.at("problems"));
    CHECK(std::find(codes.begin(), codes.end(), "light_well_not_below_ground") != codes.end());
}

TEST_CASE("lightwell set changes the values and remove takes it away", "[cli][belowground]") {
    Sample sample("lightwell-set");
    makeBasement(sample);
    REQUIRE(sample.run({"lightwell", "add", "--floor", "f2", "--rect", "6,1,2,2"}).exitCode == kExitOk);
    const auto set = sample.run({"lightwell", "set", "lw1", "--depth", "2", "--grating", "on"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK_THAT(set.answer.at("result").at("depth").get<double>(), WithinAbs(2.0, 1e-9));
    CHECK(set.answer.at("result").at("grating") == true);
    const auto none = sample.run({"lightwell", "set", "lw1", "--depth", "none"});
    REQUIRE(none.exitCode == kExitOk);
    CHECK(none.answer.at("result").at("depth").is_null());

    CHECK(errorCode(sample.run({"lightwell", "set", "lw9", "--grating", "on"})) == "not_found");
    CHECK(sample.run({"lightwell", "set", "lw1"}).exitCode == kExitBadArguments);

    const auto removed = sample.run({"lightwell", "remove", "lw1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "lw1");
    CHECK(sample.run({"lightwell", "list"}).answer.at("result").at("light_wells").empty());
    CHECK(errorCode(sample.run({"lightwell", "remove", "lw1"})) == "not_found");
}

TEST_CASE("lightwell add refuses what cannot be a light well", "[cli][belowground]") {
    Sample sample("lightwell-bad");
    makeBasement(sample);
    const auto before = readFile(sample.folder / "plan.json");
    CHECK(sample.run({"lightwell", "add", "--floor", "f2"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"lightwell", "add", "--floor", "f2", "--rect", "6,1,2"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"lightwell", "add", "--floor", "f2", "--rect", "6,1,2,2", "--points", "0,0 1,0 1,1"}).exitCode ==
          kExitBadArguments);
    CHECK(sample.run({"lightwell", "add", "--floor", "f2", "--rect", "6,1,2,2", "--depth", "deep"}).exitCode ==
          kExitBadArguments);
    CHECK(errorCode(sample.run({"lightwell", "add", "--floor", "f9", "--rect", "6,1,2,2"})) == "not_found");
    CHECK(errorCode(sample.run({"lightwell", "add", "--floor", "f2", "--points", "0,0 2,2 4,0 0,3"})) == "invalid_value");
    CHECK(errorCode(sample.run({"lightwell", "add", "--floor", "f2", "--rect", "6,1,2,2", "--depth", "0.01"})) ==
          "invalid_value");
    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("stair add --down marks a stair that stands on the floor below", "[cli][belowground][stair]") {
    Sample sample("stair-down");
    makeBasement(sample);
    const auto added = sample.run({"stair", "add", "--floor", "f1", "--x", "3", "--y", "1.5", "--down"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& entry = added.answer.at("result");
    CHECK(entry.at("down") == true);
    CHECK(entry.at("floor") == "f1");
    CHECK_THAT(entry.at("rise").get<double>(), WithinAbs(2.8, 1e-9));
    CHECK(readFile(sample.folder / "plan.json").find("\"down\"") != std::string::npos);

    const auto up = sample.run({"stair", "set", entry.at("id").get<std::string>(), "--up"});
    REQUIRE(up.exitCode == kExitOk);
    CHECK_FALSE(up.answer.at("result").contains("down"));
    CHECK(readFile(sample.folder / "plan.json").find("\"down\"") == std::string::npos);
}

TEST_CASE("stair add --down is refused with a rise, with to-floor and on the lowest floor", "[cli][belowground][stair]") {
    Sample sample("stair-down-bad");
    makeBasement(sample);
    CHECK(errorCode(sample.run({"stair", "add", "--floor", "f1", "--x", "3", "--y", "1.5", "--down", "--rise", "1"})) == "invalid_value");
    CHECK(errorCode(sample.run({"stair", "add", "--floor", "f1", "--x", "3", "--y", "1.5", "--down", "--to-floor", "f1"})) == "invalid_value");
    CHECK(errorCode(sample.run({"stair", "add", "--floor", "f2", "--x", "3", "--y", "1.5", "--down"})) == "invalid_value");
}

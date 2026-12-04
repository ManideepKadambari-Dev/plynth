#include "SampleProject.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <string>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;

TEST_CASE("wall set makes a curtain wall with its grid and keeps the grid on later changes", "[cli][curtain]") {
    Sample sample("wall-curtain");
    sample.drawRoomSquare();
    const auto made = sample.run({"wall", "set", "w1", "--kind", "curtain", "--mullion-spacing", "1.2", "--transom-spacing", "1"});
    REQUIRE(made.exitCode == kExitOk);
    const auto& wall = made.answer.at("result");
    CHECK(wall.at("kind") == "curtain");
    CHECK_THAT(wall.at("curtain").at("mullion_spacing").get<double>(), WithinAbs(1.2, 1e-9));
    CHECK_THAT(wall.at("curtain").at("transom_spacing").get<double>(), WithinAbs(1.0, 1e-9));
    CHECK_THAT(wall.at("curtain").at("mullion_width").get<double>(), WithinAbs(0.05, 1e-9));
    CHECK(wall.at("curtain").at("mullion_asset").is_null());
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK(plan.at("floors").at(0).at("walls").at(0).at("kind") == "curtain");
    CHECK_THAT(plan.at("floors").at(0).at("walls").at(0).at("curtain").at("mullion_spacing").get<double>(), WithinAbs(1.2, 1e-9));

    const auto width = sample.run({"wall", "set", "w1", "--mullion-width", "0.08", "--mullion-asset", "none"});
    REQUIRE(width.exitCode == kExitOk);
    CHECK_THAT(width.answer.at("result").at("curtain").at("mullion_width").get<double>(), WithinAbs(0.08, 1e-9));
    CHECK_THAT(width.answer.at("result").at("curtain").at("mullion_spacing").get<double>(), WithinAbs(1.2, 1e-9));

    const auto solid = sample.run({"wall", "set", "w1", "--kind", "solid"});
    REQUIRE(solid.exitCode == kExitOk);
    CHECK_FALSE(solid.answer.at("result").contains("curtain"));
    const auto after = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK_FALSE(after.at("floors").at(0).at("walls").at(0).contains("curtain"));
}

TEST_CASE("wall set refuses curtain options that do not fit", "[cli][curtain]") {
    Sample sample("wall-curtain-refused");
    sample.drawRoomSquare();
    CHECK(sample.run({"wall", "set", "w1", "--mullion-spacing", "1.2"}).exitCode == kExitBadArguments);
    const auto spacing = sample.run({"wall", "set", "w1", "--kind", "curtain", "--mullion-spacing", "0.1"});
    CHECK(spacing.exitCode == kExitFailed);
    CHECK(errorCode(spacing) == "invalid_value");
    const auto material = sample.run({"wall", "set", "w1", "--kind", "curtain", "--glass-material", "bad id"});
    CHECK(material.exitCode != kExitOk);
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK_FALSE(plan.at("floors").at(0).at("walls").at(0).contains("kind"));
}

TEST_CASE("stair-core add makes a lift with its pit, overrun and car", "[cli][lift]") {
    Sample sample("core-lift");
    sample.drawRoomSquare();
    const auto added = sample.run({"stair-core", "add", "--rect", "6,3,3,3", "--kind", "lift", "--pit", "1.5", "--overrun", "2",
                                   "--car", "no"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& core = added.answer.at("result");
    CHECK(core.at("kind") == "lift");
    CHECK_THAT(core.at("pit_depth").get<double>(), WithinAbs(1.5, 1e-9));
    CHECK_THAT(core.at("overrun").get<double>(), WithinAbs(2.0, 1e-9));
    CHECK(core.at("car") == false);
    CHECK(core.at("lift_door_asset").is_null());
    CHECK(core.at("problems").empty());
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK(plan.at("stair_cores").at(0).at("kind") == "lift");

    const auto changed = sample.run({"stair-core", "set", "sk1", "--car", "yes", "--pit", "0"});
    REQUIRE(changed.exitCode == kExitOk);
    CHECK(changed.answer.at("result").at("car") == true);
    CHECK_THAT(changed.answer.at("result").at("pit_depth").get<double>(), WithinAbs(0.0, 1e-9));

    const auto listed = sample.run({"stair-core", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("result").at("stair_cores").at(0).at("kind") == "lift");

    const auto stair = sample.run({"stair-core", "set", "sk1", "--kind", "stair"});
    REQUIRE(stair.exitCode == kExitOk);
    CHECK_FALSE(stair.answer.at("result").contains("kind"));
}

TEST_CASE("stair-core refuses lift options that do not fit", "[cli][lift]") {
    Sample sample("core-lift-refused");
    sample.drawRoomSquare();
    CHECK(sample.run({"stair-core", "add", "--rect", "6,3,3,3", "--pit", "1"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"stair-core", "add", "--rect", "6,3,3,3", "--kind", "escalator"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"stair-core", "add", "--rect", "6,3,3,3", "--kind", "lift", "--car", "maybe"}).exitCode == kExitBadArguments);
    const auto deep = sample.run({"stair-core", "add", "--rect", "6,3,3,3", "--kind", "lift", "--pit", "4"});
    CHECK(deep.exitCode == kExitFailed);
    CHECK(errorCode(deep) == "invalid_value");
    const auto stair = sample.run({"stair-core", "add", "--rect", "6,3,3,3"});
    REQUIRE(stair.exitCode == kExitOk);
    CHECK_FALSE(stair.answer.at("result").contains("kind"));
    CHECK(sample.run({"stair-core", "set", "sk1", "--overrun", "2"}).exitCode == kExitBadArguments);
}

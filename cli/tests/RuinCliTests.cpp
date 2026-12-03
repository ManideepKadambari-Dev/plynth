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

TEST_CASE("ruin show answers null for a whole building", "[cli][ruin]") {
    Sample sample("ruin-show-none");
    sample.drawRoomSquare();
    const auto shown = sample.run({"ruin", "show"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("command") == "ruin show");
    CHECK(shown.answer.at("result").at("ruin").is_null());
    CHECK(shown.answer.at("result").at("floors").empty());
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK_FALSE(plan.contains("ruin"));
}

TEST_CASE("ruin set makes a ruin with the defaults and keeps what is left out", "[cli][ruin]") {
    Sample sample("ruin-set");
    sample.drawRoomSquare();
    const auto made = sample.run({"ruin", "set"});
    REQUIRE(made.exitCode == kExitOk);
    const auto& ruin = made.answer.at("result").at("ruin");
    CHECK(ruin.at("seed") == 1);
    CHECK_THAT(ruin.at("amount").get<double>(), WithinAbs(0.5, 1e-9));
    CHECK(ruin.at("roofs") == true);
    CHECK(ruin.at("glass") == true);
    CHECK(ruin.at("rubble") == true);
    CHECK(ruin.at("rubble_asset").is_null());
    const auto& floors = made.answer.at("result").at("floors");
    REQUIRE(floors.size() == 1);
    CHECK(floors.at(0).at("floor") == "f1");
    CHECK(floors.at(0).contains("wall_breaks"));
    CHECK(floors.at(0).contains("ruined_openings"));

    const auto changed = sample.run({"ruin", "set", "--seed", "42", "--amount", "0.8", "--glass", "off", "--rubble", "off"});
    REQUIRE(changed.exitCode == kExitOk);
    const auto& now = changed.answer.at("result").at("ruin");
    CHECK(now.at("seed") == 42);
    CHECK_THAT(now.at("amount").get<double>(), WithinAbs(0.8, 1e-9));
    CHECK(now.at("roofs") == true);
    CHECK(now.at("glass") == false);
    CHECK(now.at("rubble") == false);
    CHECK(changed.answer.at("result").at("floors").at(0).at("rubble_heaps") == 0);

    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK(plan.at("ruin").at("seed") == 42);
    CHECK(plan.at("ruin").at("glass") == false);

    // The same seed gives the same answer.
    const auto again = sample.run({"ruin", "show"});
    REQUIRE(again.exitCode == kExitOk);
    CHECK(again.answer.at("result") == changed.answer.at("result"));
}

TEST_CASE("ruin set refuses an amount out of range and leaves the plan as it was", "[cli][ruin]") {
    Sample sample("ruin-bad");
    sample.drawRoomSquare();
    const auto refused = sample.run({"ruin", "set", "--amount", "1.5"});
    CHECK(refused.exitCode == kExitFailed);
    CHECK(errorCode(refused) == "invalid_value");
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK_FALSE(plan.contains("ruin"));
    CHECK(sample.run({"ruin", "set", "--roofs", "maybe"}).exitCode == kExitBadArguments);
}

TEST_CASE("ruin set refuses a rubble asset the library does not have", "[cli][ruin]") {
    Sample sample("ruin-asset-missing");
    sample.drawRoomSquare();
    const auto refused = sample.run({"ruin", "set", "--rubble-asset", "no_such_heap"});
    CHECK(refused.exitCode == kExitFailed);
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK_FALSE(plan.contains("ruin"));
}

TEST_CASE("ruin clear builds the building whole again", "[cli][ruin]") {
    Sample sample("ruin-clear");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"ruin", "set", "--amount", "0.3"}).exitCode == kExitOk);
    const auto cleared = sample.run({"ruin", "clear"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK(cleared.answer.at("result").at("ruin").is_null());
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK_FALSE(plan.contains("ruin"));
    CHECK(sample.run({"ruin", "clear"}).exitCode == kExitOk);
}

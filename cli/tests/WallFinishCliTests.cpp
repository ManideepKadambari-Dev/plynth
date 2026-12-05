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

TEST_CASE("wall set adds, changes and removes half-timber framing", "[cli][halftimber]") {
    Sample sample("wall-half-timber");
    sample.drawRoomSquare();
    const auto made = sample.run({"wall", "set", "w1", "--half-timber", "cross", "--timber-spacing", "1.5", "--timber-side", "left"});
    REQUIRE(made.exitCode == kExitOk);
    const auto& timber = made.answer.at("result").at("half_timber");
    CHECK(timber.at("pattern") == "cross");
    CHECK(timber.at("side") == "left");
    CHECK_THAT(timber.at("spacing").get<double>(), WithinAbs(1.5, 1e-9));
    CHECK_THAT(timber.at("member_width").get<double>(), WithinAbs(0.2, 1e-9));
    CHECK(timber.at("asset").is_null());
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK(plan.at("floors").at(0).at("walls").at(0).at("half_timber").at("pattern") == "cross");

    const auto width = sample.run({"wall", "set", "w1", "--timber-width", "0.15", "--timber-side", "outside"});
    REQUIRE(width.exitCode == kExitOk);
    CHECK_THAT(width.answer.at("result").at("half_timber").at("member_width").get<double>(), WithinAbs(0.15, 1e-9));
    CHECK(width.answer.at("result").at("half_timber").at("pattern") == "cross");
    CHECK(width.answer.at("result").at("half_timber").at("side").is_null());

    const auto removed = sample.run({"wall", "set", "w1", "--half-timber", "none"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK_FALSE(removed.answer.at("result").contains("half_timber"));
    const auto after = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK_FALSE(after.at("floors").at(0).at("walls").at(0).contains("half_timber"));
}

TEST_CASE("wall set refuses half-timber options that do not fit", "[cli][halftimber]") {
    Sample sample("wall-half-timber-refused");
    sample.drawRoomSquare();
    CHECK(sample.run({"wall", "set", "w1", "--timber-spacing", "1.2"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"wall", "set", "w1", "--half-timber", "zigzag_unknown"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"wall", "set", "w1", "--half-timber", "braced", "--timber-side", "up"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"wall", "set", "w1", "--half-timber", "none", "--timber-depth", "0.1"}).exitCode == kExitBadArguments);
    const auto spacing = sample.run({"wall", "set", "w1", "--half-timber", "braced", "--timber-spacing", "0.1"});
    CHECK(spacing.exitCode == kExitFailed);
    CHECK(errorCode(spacing) == "invalid_value");
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK_FALSE(plan.at("floors").at(0).at("walls").at(0).contains("half_timber"));
}

TEST_CASE("wall finishes lists the patterns, profiles and notches", "[cli][halftimber][logwall]") {
    Sample sample("wall-finishes");
    const auto listed = sample.run({"wall", "finishes"});
    REQUIRE(listed.exitCode == kExitOk);
    const auto& result = listed.answer.at("result");
    CHECK(result.at("half_timber_patterns").size() >= 4);
    CHECK(result.at("log_profiles").size() >= 3);
    CHECK(result.at("log_notches").size() >= 3);
}

TEST_CASE("wall set makes a log wall with its logs and drops them when the wall is made solid again", "[cli][logwall]") {
    Sample sample("wall-log");
    sample.drawRoomSquare();
    const auto made = sample.run({"wall", "set", "w1", "--kind", "log", "--log-profile", "square", "--log-size", "0.3"});
    REQUIRE(made.exitCode == kExitOk);
    const auto& wall = made.answer.at("result");
    CHECK(wall.at("kind") == "log");
    CHECK(wall.at("log").at("profile") == "square");
    CHECK(wall.at("log").at("notch") == "saddle");
    CHECK_THAT(wall.at("log").at("size").get<double>(), WithinAbs(0.3, 1e-9));
    CHECK_THAT(wall.at("thickness").get<double>(), WithinAbs(0.3, 1e-9));
    CHECK(wall.at("log").at("corner_asset").is_null());

    const auto notch = sample.run({"wall", "set", "w1", "--log-notch", "butt", "--log-overhang", "0.2"});
    REQUIRE(notch.exitCode == kExitOk);
    CHECK(notch.answer.at("result").at("log").at("notch") == "butt");
    CHECK(notch.answer.at("result").at("log").at("profile") == "square");

    const auto solid = sample.run({"wall", "set", "w1", "--kind", "solid"});
    REQUIRE(solid.exitCode == kExitOk);
    CHECK_FALSE(solid.answer.at("result").contains("log"));
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK_FALSE(plan.at("floors").at(0).at("walls").at(0).contains("log"));
    CHECK_FALSE(plan.at("floors").at(0).at("walls").at(0).contains("kind"));
}

TEST_CASE("wall set refuses log options that do not fit", "[cli][logwall]") {
    Sample sample("wall-log-refused");
    sample.drawRoomSquare();
    CHECK(sample.run({"wall", "set", "w1", "--log-size", "0.3"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"wall", "set", "w1", "--kind", "log", "--log-profile", "hexagon_unknown"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"wall", "set", "w1", "--kind", "log", "--log-notch", "glued"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"wall", "set", "w1", "--kind", "stone"}).exitCode == kExitBadArguments);
    const auto size = sample.run({"wall", "set", "w1", "--kind", "log", "--log-size", "2"});
    CHECK(size.exitCode == kExitFailed);
    CHECK(errorCode(size) == "invalid_value");
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK_FALSE(plan.at("floors").at(0).at("walls").at(0).contains("kind"));
}

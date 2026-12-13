#include "SampleProject.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <string>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::readFile;
using plynth::cli::testing::runChecked;
using plynth::cli::testing::Sample;

TEST_CASE("ceiling set gives a room a false ceiling, changes it and removes it", "[cli][falseceiling]") {
    Sample sample("ceiling-set");
    sample.drawRoomSquare();
    const auto set = sample.run({"ceiling", "set", "r1", "--style", "cove", "--drop", "0.4", "--border", "0.5"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("command") == "ceiling set");
    const auto& result = set.answer.at("result");
    CHECK(result.at("room") == "r1");
    CHECK(result.at("false_ceiling").at("style") == "cove");
    CHECK_THAT(result.at("false_ceiling").at("drop").get<double>(), WithinAbs(0.4, 1e-9));
    CHECK(result.at("false_ceiling").at("cove_light") == true);
    CHECK(result.at("problems").empty());

    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK(plan.at("floors").at(0).at("rooms").at(0).at("false_ceiling").at("style") == "cove");

    const auto changed = sample.run({"ceiling", "set", "r1", "--cove-light", "off"});
    REQUIRE(changed.exitCode == kExitOk);
    CHECK(changed.answer.at("result").at("false_ceiling").at("cove_light") == false);
    CHECK(changed.answer.at("result").at("false_ceiling").at("style") == "cove");

    const auto shown = sample.run({"ceiling", "show", "r1"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("result").at("false_ceiling").at("cove_light") == false);

    const auto removed = sample.run({"ceiling", "set", "r1", "--none"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("false_ceiling").is_null());
    const auto after = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK_FALSE(after.at("floors").at(0).at("rooms").at(0).contains("false_ceiling"));
}

TEST_CASE("ceiling set refuses bad styles, values and rooms", "[cli][falseceiling]") {
    Sample sample("ceiling-set-refused");
    sample.drawRoomSquare();
    CHECK(sample.run({"ceiling", "set", "r1"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"ceiling", "set", "r1", "--none", "--drop", "0.3"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"ceiling", "set", "r1", "--style", "dome"})) == "invalid_value");
    CHECK(errorCode(sample.run({"ceiling", "set", "r1", "--drop", "5"})) == "invalid_value");
    CHECK(errorCode(sample.run({"ceiling", "set", "r9", "--style", "flat"})) == "not_found");
    const auto styles = runChecked({"ceiling", "styles"}, sample.temp.path());
    REQUIRE(styles.exitCode == kExitOk);
    CHECK(styles.answer.at("result").at("styles").size() == 4);
}

TEST_CASE("fixture add, set, list and remove work on a room's ceiling", "[cli][fixtures]") {
    Sample sample("fixture-add");
    sample.drawRoomSquare();
    const auto added = sample.run({"fixture", "add", "--room", "r1", "--power", "6"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& set = added.answer.at("result");
    CHECK(set.at("id") == "cf1");
    CHECK(set.at("kind") == "downlight");
    CHECK(set.at("layout") == "grid");
    CHECK_THAT(set.at("power_used").get<double>(), WithinAbs(6.0, 1e-9));
    // 6 W is 600 lm, less when the room's share of light is smaller; never below the least a fixture gets.
    CHECK(set.at("lumens_each").get<double>() > 0.0);
    CHECK(set.at("lumens_each").get<double>() <= 600.0);
    CHECK(set.at("fixtures").get<int>() > 0);
    CHECK(set.at("positions").size() == set.at("fixtures").get<std::size_t>());

    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK(plan.at("floors").at(0).at("ceiling_fixtures").size() == 1);

    const auto changed = sample.run({"fixture", "set", "cf1", "--kind", "smoke_detector", "--layout", "point", "--at", "3,5"});
    REQUIRE(changed.exitCode == kExitOk);
    CHECK(changed.answer.at("result").at("fixtures") == 1);
    CHECK_THAT(changed.answer.at("result").at("power_used").get<double>(), WithinAbs(0.0, 1e-9));
    CHECK_THAT(changed.answer.at("result").at("lumens_each").get<double>(), WithinAbs(0.0, 1e-9));

    CHECK(sample.run({"fixture", "set", "cf1"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"fixture", "set", "cf1", "--at", "here"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"fixture", "set", "cf1", "--kind", "chandelier"})) == "invalid_value");
    CHECK(errorCode(sample.run({"fixture", "set", "cf9", "--count", "2"})) == "not_found");
    CHECK(errorCode(sample.run({"fixture", "add", "--room", "r9"})) == "not_found");

    const auto listed = sample.run({"fixture", "list", "--room", "r1"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("result").at("fixtures").size() == 1);
    CHECK(runChecked({"fixture", "kinds"}, sample.temp.path()).answer.at("result").at("kinds").size() == 8);

    REQUIRE(sample.run({"fixture", "remove", "cf1"}).exitCode == kExitOk);
    CHECK(sample.run({"fixture", "list"}).answer.at("result").at("fixtures").empty());
}

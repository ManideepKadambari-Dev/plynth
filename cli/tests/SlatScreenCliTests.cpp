#include "SampleProject.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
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

// Runs slat-screen add on the north wall w1 of the sample room, on its outer face, with extra options.
plynth::cli::testing::Outcome addScreen(const Sample& sample, const std::vector<std::string>& extra = {}) {
    std::vector<std::string> args = {"slat-screen", "add", "--wall", "w1", "--side", "left"};
    args.insert(args.end(), extra.begin(), extra.end());
    return sample.run(args);
}

}

TEST_CASE("slat-screen add makes a screen with the defaults and saves it", "[cli][slats]") {
    Sample sample("slat-add");
    sample.drawRoomSquare();
    const auto added = addScreen(sample);
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("command") == "slat-screen add");
    const auto& screen = added.answer.at("result");
    CHECK(screen.at("id") == "sl1");
    CHECK(screen.at("floor") == "f1");
    CHECK(screen.at("wall") == "w1");
    CHECK(screen.at("side") == "left");
    CHECK(screen.at("start").is_null());
    CHECK(screen.at("end").is_null());
    CHECK(screen.at("top").is_null());
    CHECK_THAT(screen.at("offset").get<double>(), WithinAbs(0.1, 1e-9));
    CHECK_THAT(screen.at("slat_width").get<double>(), WithinAbs(0.06, 1e-9));
    CHECK_THAT(screen.at("gap").get<double>(), WithinAbs(0.04, 1e-9));
    CHECK(screen.at("direction") == "vertical");
    CHECK(screen.at("material").is_null());
    CHECK(screen.at("slats") == 40);
    CHECK(screen.at("problems").empty());

    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    const auto& saved = plan.at("floors").at(0).at("slat_screens");
    REQUIRE(saved.size() == 1);
    CHECK(saved.at(0).at("wall") == "w1");
    CHECK(saved.at(0).at("direction") == "vertical");
}

TEST_CASE("slat-screen add takes a range, heights and slat sizes", "[cli][slats]") {
    Sample sample("slat-add-options");
    sample.drawRoomSquare();
    const auto added = addScreen(sample, {"--start", "1", "--end", "3", "--offset", "0.2", "--bottom", "0.3", "--top", "2.4",
                                          "--slat-width", "0.1", "--slat-depth", "0.05", "--gap", "0.1", "--direction",
                                          "horizontal"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& screen = added.answer.at("result");
    CHECK_THAT(screen.at("start").get<double>(), WithinAbs(1.0, 1e-9));
    CHECK_THAT(screen.at("end").get<double>(), WithinAbs(3.0, 1e-9));
    CHECK_THAT(screen.at("top").get<double>(), WithinAbs(2.4, 1e-9));
    CHECK(screen.at("direction") == "horizontal");
    CHECK(screen.at("slats") == 11);
}

TEST_CASE("slat-screen add refuses a missing or unknown wall and bad values", "[cli][slats]") {
    Sample sample("slat-add-refused");
    sample.drawRoomSquare();
    CHECK(sample.run({"slat-screen", "add"}).exitCode == kExitBadArguments);
    const auto unknown = sample.run({"slat-screen", "add", "--wall", "w99"});
    CHECK(unknown.exitCode == kExitFailed);
    CHECK(errorCode(unknown) == "not_found");
    CHECK(errorCode(addScreen(sample, {"--offset", "5"})) == "invalid_value");
    CHECK(errorCode(addScreen(sample, {"--gap", "0"})) == "invalid_value");
    CHECK(errorCode(addScreen(sample, {"--direction", "diagonal"})) == "invalid_value");
    CHECK(errorCode(addScreen(sample, {"--start", "3", "--end", "2"})) == "invalid_value");
    CHECK(sample.run({"slat-screen", "add", "--wall", "w1", "--side", "up"}).exitCode == kExitBadArguments);
    const auto listed = sample.run({"slat-screen", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("result").at("slat_screens").empty());
}

TEST_CASE("slat-screen set changes some values and keeps the rest", "[cli][slats]") {
    Sample sample("slat-set");
    sample.drawRoomSquare();
    REQUIRE(addScreen(sample, {"--start", "1", "--end", "3"}).exitCode == kExitOk);
    const auto set = sample.run({"slat-screen", "set", "sl1", "--gap", "0.2", "--top", "2"});
    REQUIRE(set.exitCode == kExitOk);
    const auto& screen = set.answer.at("result");
    CHECK_THAT(screen.at("gap").get<double>(), WithinAbs(0.2, 1e-9));
    CHECK_THAT(screen.at("top").get<double>(), WithinAbs(2.0, 1e-9));
    CHECK_THAT(screen.at("start").get<double>(), WithinAbs(1.0, 1e-9));

    const auto whole = sample.run({"slat-screen", "set", "sl1", "--full-length", "--full-height"});
    REQUIRE(whole.exitCode == kExitOk);
    CHECK(whole.answer.at("result").at("start").is_null());
    CHECK(whole.answer.at("result").at("end").is_null());
    CHECK(whole.answer.at("result").at("top").is_null());

    CHECK(sample.run({"slat-screen", "set", "sl1"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"slat-screen", "set", "sl9", "--gap", "0.1"})) == "not_found");
    CHECK(errorCode(sample.run({"slat-screen", "set", "sl1", "--wall", "w99"})) == "not_found");
    CHECK(errorCode(sample.run({"slat-screen", "set", "sl1", "--slat-width", "9"})) == "invalid_value");
}

TEST_CASE("slat-screen list shows the problems and remove takes a screen away", "[cli][slats]") {
    Sample sample("slat-list-remove");
    sample.drawRoomSquare();
    REQUIRE(addScreen(sample).exitCode == kExitOk);
    REQUIRE(addScreen(sample, {"--start", "3", "--end", "9"}).exitCode == kExitOk);
    const auto listed = sample.run({"slat-screen", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    const auto& screens = listed.answer.at("result").at("slat_screens");
    REQUIRE(screens.size() == 2);
    CHECK(screens.at(0).at("problems").empty());
    REQUIRE(screens.at(1).at("problems").size() == 1);
    CHECK(screens.at(1).at("problems").at(0).at("code") == "slat_screen_outside_wall");

    CHECK(sample.run({"slat-screen", "list", "--floor", "f9"}).exitCode == kExitFailed);
    CHECK(sample.run({"slat-screen", "list", "--floor", "f1"}).answer.at("result").at("slat_screens").size() == 2);

    const auto removed = sample.run({"slat-screen", "remove", "sl1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "sl1");
    CHECK(errorCode(sample.run({"slat-screen", "remove", "sl1"})) == "not_found");
    CHECK(sample.run({"slat-screen", "list"}).answer.at("result").at("slat_screens").size() == 1);
}

TEST_CASE("a wall with a slat screen is in use unless removed with --cascade", "[cli][slats]") {
    Sample sample("slat-wall-remove");
    sample.drawRoomSquare();
    REQUIRE(addScreen(sample).exitCode == kExitOk);
    CHECK(sample.run({"wall", "remove", "sl1"}).exitCode == kExitFailed);
    REQUIRE(sample.run({"room", "remove", "r1"}).exitCode == kExitOk);
    CHECK(errorCode(sample.run({"wall", "remove", "w1"})) == "in_use");
    REQUIRE(sample.run({"wall", "remove", "w1", "--cascade"}).exitCode == kExitOk);
    const auto listed = sample.run({"slat-screen", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("result").at("slat_screens").empty());
}

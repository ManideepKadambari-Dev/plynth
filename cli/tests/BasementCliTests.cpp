#include "SampleProject.h"

#include <plynth/cli/Cli.h>
#include <plynth/core/Stairs.h>
#include <plynth/core/commands/GroundCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;

namespace {

// A test stair type: a ramp three times as steep as a ramp may be.
class SteepRamp final : public plynth::StairType {
public:
    std::string_view id() const override { return "test_steep_ramp"; }
    std::string_view name() const override { return "Steep ramp"; }
    int sortKey() const override { return 900; }
    bool usesTurn() const override { return false; }

    // One sloped solid, its length a third of a ramp's.
    plynth::StairShape shape(const plynth::StairInput& input) const override {
        const double length = input.rise / (3.0 * plynth::kMaxRampSlope);
        const double half = input.width / 2.0;
        plynth::StairStep step;
        step.outline = {{-half, 0.0}, {half, 0.0}, {half, length}, {-half, length}};
        step.top = input.rise;
        step.slopedTop = {0.0, 0.0, input.rise, input.rise};
        plynth::StairShape shape;
        shape.steps.push_back(std::move(step));
        shape.walkLine = {{0.0, 0.0}, {0.0, length}};
        return shape;
    }
};

// The floor entry with an id in a list of floor entries.
nlohmann::json floorIn(const nlohmann::json& floors, const std::string& id) {
    for (const auto& entry : floors) {
        if (entry.at("id") == id) {
            return entry;
        }
    }
    return {};
}

// The codes in a list of problems.
std::vector<std::string> codesOf(const nlohmann::json& problems) {
    std::vector<std::string> codes;
    for (const auto& problem : problems) {
        codes.push_back(problem.at("code").get<std::string>());
    }
    return codes;
}

// The problem with a code in a list of problems, or null when there is none.
nlohmann::json problemWith(const nlohmann::json& problems, const std::string& code) {
    for (const auto& problem : problems) {
        if (problem.at("code") == code) {
            return problem;
        }
    }
    return nullptr;
}

// A sample whose first floor f1 has the 4 m square of walls, with a basement f2 under it (ceiling 2.6, so a rise
// of 2.8) and f1 set as the ground floor.
void makeBasement(const Sample& sample) {
    sample.drawSquare();
    REQUIRE(sample.run({"floor", "add", "--below", "f1", "--name", "Basement", "--ceiling-height", "2.6"}).exitCode ==
            kExitOk);
    REQUIRE(sample.run({"floor", "ground", "f1"}).exitCode == kExitOk);
}

}

TEST_CASE("floor ground puts the floors before it below ground", "[cli][floor][basement]") {
    Sample sample("floor-ground");
    REQUIRE(sample.run({"floor", "add", "--name", "Upper"}).exitCode == kExitOk);
    const auto before = sample.run({"floor", "list"}).answer.at("result");
    CHECK(before.at("ground_floor") == "f1");
    CHECK(floorIn(before.at("floors"), "f1").at("ground") == true);
    CHECK(floorIn(before.at("floors"), "f1").at("below_ground") == false);
    CHECK(floorIn(before.at("floors"), "f2").at("ground") == false);

    const auto set = sample.run({"floor", "ground", "f2"});
    REQUIRE(set.exitCode == kExitOk);
    const auto& result = set.answer.at("result");
    CHECK(result.at("ground_floor") == "f2");
    const auto lower = floorIn(result.at("floors"), "f1");
    CHECK_THAT(lower.at("elevation").get<double>(), WithinAbs(-3.2, 1e-9));
    CHECK(lower.at("below_ground") == true);
    CHECK(lower.at("ground") == false);
    const auto ground = floorIn(result.at("floors"), "f2");
    CHECK(ground.at("elevation") == 0.0);
    CHECK(ground.at("ground") == true);
    CHECK(ground.at("below_ground") == false);

    const auto list = sample.run({"floor", "list"}).answer.at("result");
    CHECK(list.at("ground_floor") == "f2");
    CHECK_THAT(floorIn(list.at("floors"), "f1").at("elevation").get<double>(), WithinAbs(-3.2, 1e-9));

    const auto info = sample.run({"project", "info"}).answer.at("result").at("plan");
    CHECK(info.at("ground_floor") == "f2");
    const auto infoLower = floorIn(info.at("floors"), "f1");
    CHECK_THAT(infoLower.at("elevation").get<double>(), WithinAbs(-3.2, 1e-9));
    CHECK(infoLower.at("below_ground") == true);
    CHECK(floorIn(info.at("floors"), "f2").at("ground") == true);

    const auto cleared = sample.run({"floor", "ground", "none"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK(cleared.answer.at("result").at("ground_floor") == "f1");
    CHECK(floorIn(cleared.answer.at("result").at("floors"), "f1").at("elevation") == 0.0);
}

TEST_CASE("floor ground refuses an unknown floor and a missing id", "[cli][floor][basement]") {
    Sample sample("floor-ground-bad");
    const auto before = readFile(sample.folder / "plan.json");
    CHECK(errorCode(sample.run({"floor", "ground", "f9"})) == "not_found");
    CHECK(sample.run({"floor", "ground"}).exitCode == kExitBadArguments);
    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("removing the ground floor puts the lowest floor at ground level", "[cli][floor][basement]") {
    Sample sample("floor-ground-remove");
    REQUIRE(sample.run({"floor", "add"}).exitCode == kExitOk);
    REQUIRE(sample.run({"floor", "ground", "f2"}).exitCode == kExitOk);
    REQUIRE(sample.run({"floor", "remove", "f2", "--yes"}).exitCode == kExitOk);
    const auto list = sample.run({"floor", "list"}).answer.at("result");
    CHECK(list.at("ground_floor") == "f1");
    CHECK(floorIn(list.at("floors"), "f1").at("elevation") == 0.0);
}

TEST_CASE("a basement floor sits one floor rise below ground", "[cli][floor][basement]") {
    Sample sample("basement-floor");
    makeBasement(sample);
    const auto list = sample.run({"floor", "list"}).answer.at("result");
    CHECK(list.at("ground_floor") == "f1");
    const auto basement = floorIn(list.at("floors"), "f2");
    CHECK(basement.at("name") == "Basement");
    CHECK_THAT(basement.at("elevation").get<double>(), WithinAbs(-2.8, 1e-9));
    CHECK(basement.at("below_ground") == true);
    CHECK(floorIn(list.at("floors"), "f1").at("elevation") == 0.0);
}

TEST_CASE("stair add --type ramp makes a ramp up from a basement to the ground", "[cli][stair][basement]") {
    Sample sample("basement-ramp");
    makeBasement(sample);
    const auto added =
        sample.run({"stair", "add", "--floor", "f2", "--type", "ramp", "--x", "7", "--y", "-20", "--width", "3",
                    "--rot", "0"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& entry = added.answer.at("result");
    CHECK(entry.at("type") == "ramp");
    CHECK(entry.at("ramp") == true);
    CHECK(entry.at("floor") == "f2");
    CHECK(entry.at("to_floor") == "f1");
    CHECK(entry.at("width") == 3.0);
    CHECK(entry.at("own_rise").is_null());
    CHECK_THAT(entry.at("rise").get<double>(), WithinAbs(2.8, 1e-9));
    CHECK_THAT(entry.at("length").get<double>(), WithinAbs(2.8 / plynth::kMaxRampSlope, 1e-3));
    CHECK(entry.at("problems").empty());

    const auto types = plynth::cli::testing::runChecked({"stair", "types"}).answer.at("result").at("types");
    bool listed = false;
    for (const auto& type : types) {
        listed = listed || type.at("id") == "ramp";
    }
    CHECK(listed);
}

TEST_CASE("a ramp that is too long is a warning and a lower rise clears it", "[cli][stair][basement]") {
    Sample sample("ramp-too-long");
    makeBasement(sample);
    const auto added =
        sample.run({"stair", "add", "--floor", "f1", "--type", "ramp", "--rise", "5", "--x", "7", "--y", "-40"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& entry = added.answer.at("result");
    CHECK(entry.at("own_rise") == 5.0);
    const auto problem = problemWith(entry.at("problems"), "ramp_too_long");
    REQUIRE(problem.is_object());
    CHECK(problem.at("severity") == "warning");
    CHECK(problem.at("message") ==
          "Stair s1 is a ramp 33.3 m long, more than the 30.0 m a ramp should be. Lower its rise.");

    const auto lowered = sample.run({"stair", "set", "s1", "--rise", "0.9"});
    REQUIRE(lowered.exitCode == kExitOk);
    CHECK(lowered.answer.at("result").at("own_rise") == 0.9);
    CHECK(problemWith(lowered.answer.at("result").at("problems"), "ramp_too_long").is_null());

    const auto before = readFile(sample.folder / "plan.json");
    CHECK(sample.run({"stair", "set", "s1", "--rise", "high"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"stair", "set", "s1", "--rise", "7"})) == "invalid_value");
    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("a ramp steeper than the limit is an error and is not built", "[cli][stair][basement]") {
    static const bool registered = plynth::registerStairType(std::make_unique<SteepRamp>());
    (void)registered;
    REQUIRE(plynth::findStairType("test_steep_ramp") != nullptr);
    Sample sample("ramp-too-steep");
    makeBasement(sample);
    const auto added =
        sample.run({"stair", "add", "--floor", "f2", "--type", "test_steep_ramp", "--x", "7", "--y", "-10"});
    REQUIRE(added.exitCode == kExitOk);
    const auto problem = problemWith(added.answer.at("result").at("problems"), "ramp_too_steep");
    REQUIRE(problem.is_object());
    CHECK(problem.at("severity") == "error");
    CHECK(problem.at("message") == "Stair s1 is a ramp steeper than 15 percent, so it is not built.");

    const auto checked = sample.run({"build", "--check"});
    REQUIRE(checked.exitCode == kExitOk);
    const auto steep = problemWith(checked.answer.at("result").at("problems"), "ramp_too_steep");
    REQUIRE(steep.is_object());
    CHECK(steep.at("severity") == "error");
}

TEST_CASE("build --check lists a basement without walls and a ramp that is too long", "[cli][build][basement]") {
    Sample sample("basement-check");
    makeBasement(sample);
    REQUIRE(sample.run({"stair", "add", "--floor", "f1", "--type", "ramp", "--rise", "5", "--x", "7", "--y", "-40"})
                .exitCode == kExitOk);
    const std::string plan = readFile(sample.folder / "plan.json");

    const auto checked = sample.run({"build", "--check"});
    REQUIRE(checked.exitCode == kExitOk);
    const auto& problems = checked.answer.at("result").at("problems");
    const auto noWalls = problemWith(problems, "below_ground_no_walls");
    REQUIRE(noWalls.is_object());
    CHECK(noWalls.at("severity") == "warning");
    CHECK(noWalls.at("message") ==
          "Basement is below ground level but has no walls, so nothing holds back the ground round it.");
    const auto tooLong = problemWith(problems, "ramp_too_long");
    REQUIRE(tooLong.is_object());
    CHECK(tooLong.at("severity") == "warning");
    CHECK(readFile(sample.folder / "plan.json") == plan);

    // With the basement at ground level it is no basement any more.
    REQUIRE(sample.run({"floor", "ground", "none"}).exitCode == kExitOk);
    const auto again = codesOf(sample.run({"build", "--check"}).answer.at("result").at("problems"));
    CHECK(std::find(again.begin(), again.end(), "below_ground_no_walls") == again.end());
}

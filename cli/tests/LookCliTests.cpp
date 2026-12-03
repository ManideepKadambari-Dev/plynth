#include "SampleProject.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::Sample;

namespace {

// The saved project.json of a sample.
nlohmann::json savedProject(const Sample& sample) {
    return nlohmann::json::parse(plynth::cli::testing::readFile(sample.folder / "project.json"));
}

}

TEST_CASE("look show gives everything off and a new project saves no look", "[cli][look]") {
    Sample sample("look-show");
    const auto shown = sample.run({"look", "show"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("command") == "look show");
    const auto& result = shown.answer.at("result");
    CHECK(result.at("weathering").is_null());
    CHECK(result.at("bevel").is_null());
    CHECK(result.at("weighted_normals") == false);
    CHECK(result.at("tiling_breakup") == false);
    CHECK(result.at("changes_build") == false);
    CHECK_FALSE(savedProject(sample).contains("look"));
}

TEST_CASE("look set turns weathering, bevel, weighted normals and breakup on and keeps what is left out", "[cli][look]") {
    Sample sample("look-set");
    const auto set = sample.run({"look", "set", "--weathering", "0.7", "--dirt-height", "0.9", "--streaks", "off",
                                 "--seed", "42", "--bevel", "0.004", "--weighted-normals", "on"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("command") == "look set");
    const auto& result = set.answer.at("result");
    CHECK(result.at("weathering").at("amount") == 0.7);
    CHECK(result.at("weathering").at("dirt_height") == 0.9);
    CHECK(result.at("weathering").at("streaks") == false);
    CHECK(result.at("weathering").at("edge_wear") == true);
    CHECK(result.at("weathering").at("seed") == 42);
    CHECK(result.at("bevel") == 0.004);
    CHECK(result.at("weighted_normals") == true);
    CHECK(result.at("tiling_breakup") == false);
    CHECK(result.at("changes_build") == true);

    const auto saved = savedProject(sample);
    CHECK(saved.at("look").at("weathering").at("seed") == 42);
    CHECK(saved.at("look").at("bevel") == 0.004);

    const auto breakup = sample.run({"look", "set", "--tiling-breakup", "on", "--edge-wear", "off"});
    REQUIRE(breakup.exitCode == kExitOk);
    CHECK(breakup.answer.at("result").at("tiling_breakup") == true);
    CHECK(breakup.answer.at("result").at("weathering").at("amount") == 0.7);
    CHECK(breakup.answer.at("result").at("weathering").at("edge_wear") == false);
    CHECK(breakup.answer.at("result").at("bevel") == 0.004);

    const auto off = sample.run({"look", "set", "--weathering", "none", "--bevel", "none", "--weighted-normals", "off",
                                 "--tiling-breakup", "off"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK(off.answer.at("result").at("weathering").is_null());
    CHECK(off.answer.at("result").at("bevel").is_null());
    CHECK(off.answer.at("result").at("changes_build") == false);
    CHECK_FALSE(savedProject(sample).contains("look"));
}

TEST_CASE("a weathering detail turns weathering on with its defaults", "[cli][look]") {
    Sample sample("look-detail");
    const auto set = sample.run({"look", "set", "--dirt-height", "1.5"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("weathering").at("amount") == 0.5);
    CHECK(set.answer.at("result").at("weathering").at("dirt_height") == 1.5);
    CHECK(set.answer.at("result").at("weathering").at("seed") == 1);
}

TEST_CASE("look set refuses bad values and changes nothing", "[cli][look]") {
    Sample sample("look-bad");
    CHECK(sample.run({"look", "set"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"look", "set", "--weathering", "none", "--seed", "3"}).exitCode == kExitBadArguments);

    for (const std::vector<std::string>& args : std::vector<std::vector<std::string>>{
             {"look", "set", "--weathering", "lots"},
             {"look", "set", "--weathering", "0.01"},
             {"look", "set", "--weathering", "2"},
             {"look", "set", "--dirt-height", "5"},
             {"look", "set", "--seed", "3000000000"},
             {"look", "set", "--bevel", "0.2"},
             {"look", "set", "--bevel", "0.001"},
             {"look", "set", "--bevel", "wide"},
             {"look", "set", "--streaks", "yes"},
             {"look", "set", "--weighted-normals", "1"},
             {"look", "set", "--tiling-breakup", "true"}}) {
        INFO(args.back());
        const auto refused = sample.run(args);
        CHECK(refused.exitCode == kExitFailed);
        CHECK(errorCode(refused) == "invalid_value");
    }
    CHECK_FALSE(savedProject(sample).contains("look"));
}

#include "SampleProject.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <string>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;

namespace {

// The entry of a room type in a details answer, or null.
const nlohmann::json* roomTypeEntry(const nlohmann::json& result, const std::string& type) {
    for (const auto& entry : result.at("room_types")) {
        if (entry.at("room_type") == type) {
            return &entry;
        }
    }
    return nullptr;
}

}

TEST_CASE("details show gives copings on for a new project and the room type rules", "[cli][details]") {
    Sample sample("details-show");
    const auto outcome = sample.run({"details", "show"});
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(outcome.answer.at("command") == "details show");
    const auto& result = outcome.answer.at("result");
    CHECK(result.at("coping").at("enabled") == true);
    CHECK_THAT(result.at("coping").at("thickness").get<double>(), WithinAbs(0.05, 1e-9));
    CHECK(result.at("slab_edge").at("enabled") == false);
    CHECK(result.at("slab_edge").at("profile") == "slab_edge");
    CHECK(result.at("slab_edge").at("profile_found") == true);
    CHECK(result.at("part") == "details");
    CHECK(result.at("assets").at("skirting").is_null());
    const nlohmann::json* bathroom = roomTypeEntry(result, "bathroom");
    REQUIRE(bathroom != nullptr);
    CHECK(bathroom->at("skirting") == false);
    CHECK(bathroom->at("own") == false);
    const nlohmann::json* living = roomTypeEntry(result, "living");
    REQUIRE(living != nullptr);
    CHECK(living->at("cornice") == true);
}

TEST_CASE("details set changes copings and slab edges and saves them in the plan", "[cli][details]") {
    Sample sample("details-set");
    const auto outcome = sample.run({"details", "set", "--slab-edge", "on", "--slab-edge-height", "0.3",
                                     "--coping-overhang", "0.06"});
    REQUIRE(outcome.exitCode == kExitOk);
    const auto& result = outcome.answer.at("result");
    CHECK(result.at("slab_edge").at("enabled") == true);
    CHECK_THAT(result.at("slab_edge").at("height").get<double>(), WithinAbs(0.3, 1e-9));
    CHECK_THAT(result.at("coping").at("overhang").get<double>(), WithinAbs(0.06, 1e-9));
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK(plan.at("version") == 18);
    CHECK(plan.at("details").at("slab_edge").at("enabled") == true);

    const std::string before = readFile(sample.folder / "plan.json");
    const auto none = sample.run({"details", "set"});
    CHECK(none.exitCode != kExitOk);
    CHECK(errorCode(none) == "bad_arguments");
    const auto maybe = sample.run({"details", "set", "--coping", "maybe"});
    CHECK(errorCode(maybe) == "bad_arguments");
    const auto thick = sample.run({"details", "set", "--coping-thickness", "1"});
    CHECK(errorCode(thick) == "invalid_value");
    const auto unknown = sample.run({"details", "set", "--slab-edge-profile", "no_such_profile"});
    CHECK(errorCode(unknown) == "not_found");
    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("details room-type sets and clears the rule of one room type", "[cli][details]") {
    Sample sample("details-room-type");
    const auto on = sample.run({"details", "room-type", "bathroom", "--skirting", "on"});
    REQUIRE(on.exitCode == kExitOk);
    const nlohmann::json* bathroom = roomTypeEntry(on.answer.at("result"), "bathroom");
    REQUIRE(bathroom != nullptr);
    CHECK(bathroom->at("skirting") == true);
    CHECK(bathroom->at("cornice") == false);
    CHECK(bathroom->at("own") == true);

    const auto back = sample.run({"details", "room-type", "bathroom", "--skirting", "default"});
    REQUIRE(back.exitCode == kExitOk);
    const nlohmann::json* again = roomTypeEntry(back.answer.at("result"), "bathroom");
    REQUIRE(again != nullptr);
    CHECK(again->at("skirting") == false);
    CHECK(again->at("own") == false);

    CHECK(errorCode(sample.run({"details", "room-type", "bathroom"})) == "bad_arguments");
    CHECK(errorCode(sample.run({"details", "room-type", "bathroom", "--cornice", "yes"})) == "bad_arguments");
}

TEST_CASE("part roles lists every detail role on the part details", "[cli][details][partasset]") {
    Sample sample("details-roles");
    const auto outcome = sample.run({"part", "roles", "details"});
    REQUIRE(outcome.exitCode == kExitOk);
    const auto& roles = outcome.answer.at("result").at("roles");
    REQUIRE(roles.size() == 6);
    CHECK(roles.at(0).at("role") == "skirting");
    CHECK(roles.at(0).at("host") == "details");
    CHECK(roles.at(0).at("fit") == "run");
    CHECK(roles.at(2).at("role") == "casing");
    CHECK(roles.at(2).at("fit") == "box");
    CHECK(roles.at(0).at("asset").is_null());
}

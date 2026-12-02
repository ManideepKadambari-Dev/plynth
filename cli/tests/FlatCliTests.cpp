#include "SampleProject.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;

namespace {

// The codes in a flat's problem list.
std::vector<std::string> problemCodes(const nlohmann::json& flat) {
    std::vector<std::string> out;
    for (const auto& p : flat.at("problems")) {
        out.push_back(p.at("code").get<std::string>());
    }
    return out;
}

}

TEST_CASE("flat add makes a flat, flat list shows it and the plan check speaks", "[cli][flats]") {
    Sample sample("flat-add");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"opening", "add", "--wall", "w2", "--offset", "2", "--type", "door"}).exitCode == kExitOk);
    const auto added = sample.run({"flat", "add", "--name", "Flat A", "--rooms", "r1", "--front-door", "o1"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& flat = added.answer.at("result");
    CHECK(flat.at("id").get<std::string>().rfind("fa", 0) == 0);
    CHECK(flat.at("floor") == "f1");
    CHECK(flat.at("name") == "Flat A");
    CHECK(flat.at("rooms").size() == 1);
    CHECK(flat.at("front_door") == "o1");
    // The door leads outside, so the plan check says it is no corridor.
    CHECK(problemCodes(flat) == std::vector<std::string>{"flat_front_door_no_corridor"});

    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    REQUIRE(plan.at("floors").at(0).at("flats").size() == 1);

    const auto listed = sample.run({"flat", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("result").at("flats").size() == 1);
    CHECK(sample.run({"flat", "list", "--floor", "f9"}).exitCode == kExitFailed);
}

TEST_CASE("flat set renames, changes rooms and the front door, and flat remove removes it", "[cli][flats]") {
    Sample sample("flat-set");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"opening", "add", "--wall", "w2", "--offset", "2", "--type", "door"}).exitCode == kExitOk);
    REQUIRE(sample.run({"opening", "add", "--wall", "w3", "--offset", "2", "--type", "window"}).exitCode == kExitOk);
    const auto added = sample.run({"flat", "add", "--name", "Flat A", "--floor", "f1"});
    REQUIRE(added.exitCode == kExitOk);
    const std::string id = added.answer.at("result").at("id");
    CHECK(problemCodes(added.answer.at("result")) == std::vector<std::string>{"flat_no_rooms"});

    CHECK(sample.run({"flat", "set", id}).exitCode == kExitBadArguments);
    CHECK(sample.run({"flat", "set", id, "--front-door", "o1", "--no-front-door"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"flat", "set", "fa99", "--name", "X"})) == "not_found");
    CHECK(errorCode(sample.run({"flat", "set", id, "--add-room", "r9"})) == "not_found");
    CHECK(errorCode(sample.run({"flat", "set", id, "--front-door", "o2"})) == "invalid_value");

    const auto set = sample.run({"flat", "set", id, "--name", "North", "--add-room", "r1", "--front-door", "o1"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("name") == "North");
    CHECK(set.answer.at("result").at("rooms").size() == 1);
    CHECK(set.answer.at("result").at("front_door") == "o1");

    const auto taken = sample.run({"flat", "add", "--name", "B", "--rooms", "r1"});
    CHECK(errorCode(taken) == "already_exists");

    const auto cleared = sample.run({"flat", "set", id, "--remove-room", "r1", "--no-front-door"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK(cleared.answer.at("result").at("rooms").empty());
    CHECK(cleared.answer.at("result").at("front_door").is_null());

    const auto removed = sample.run({"flat", "remove", id});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == id);
    CHECK(sample.run({"flat", "list"}).answer.at("result").at("flats").empty());
    CHECK(errorCode(sample.run({"flat", "remove", id})) == "not_found");

    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK_FALSE(plan.at("floors").at(0).contains("flats"));
}

TEST_CASE("flat add needs a floor it can find", "[cli][flats]") {
    Sample sample("flat-add-floor");
    sample.drawRoomSquare();
    CHECK(sample.run({"flat", "add", "--name", "A"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"flat", "add"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"flat", "add", "--name", "A", "--floor", "f9"})) == "not_found");
    CHECK(errorCode(sample.run({"flat", "add", "--name", "  ", "--floor", "f1"})) == "invalid_value");
}

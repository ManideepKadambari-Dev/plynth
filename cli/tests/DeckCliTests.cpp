#include "MaterialLibrary.h"
#include "SampleProject.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <nlohmann/json.hpp>

#include <fstream>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::ids;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;

namespace {

// Writes a railing that stands on deck dk1 straight into the plan file, as the app would add one.
void addRailingOnDeck(const Sample& sample) {
    const auto file = sample.folder / "plan.json";
    nlohmann::json plan = nlohmann::json::parse(readFile(file));
    nlohmann::json railing = {{"id", "rl1"},
                              {"points", nlohmann::json::array({{{"x", 6.0}, {"y", 5.0}}, {{"x", 8.0}, {"y", 5.0}}})},
                              {"closed", false},
                              {"host", "dk1"},
                              {"base", 0.0},
                              {"height", 1.0},
                              {"style", "posts_rails"},
                              {"material", nullptr},
                              {"glass_material", nullptr}};
    plan.at("floors").at(0).at("railings").push_back(railing);
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << plan.dump(2);
}

}

TEST_CASE("deck add gives the deck entry with its defaults", "[cli][deck]") {
    Sample sample("deck-add");
    sample.drawRoomSquare();
    const auto added = sample.run({"deck", "add", "--points", "5,3", "8,3", "8,5", "5,5", "--top", "0.45"});
    INFO(added.text);
    REQUIRE(added.exitCode == kExitOk);
    const auto& entry = added.answer.at("result");
    CHECK(entry.at("id") == "dk1");
    CHECK(entry.at("floor") == "f1");
    CHECK(entry.at("outline").size() == 4);
    CHECK(entry.at("outline").at(1) == nlohmann::json::array({8.0, 3.0}));
    CHECK_THAT(entry.at("top").get<double>(), WithinAbs(0.45, 1e-9));
    CHECK_THAT(entry.at("thickness").get<double>(), WithinAbs(0.15, 1e-9));
    CHECK(entry.at("material").is_null());
    CHECK(entry.at("skirt") == true);
    CHECK(entry.at("skirt_material").is_null());
    CHECK_THAT(entry.at("area").get<double>(), WithinAbs(6.0, 1e-6));
    CHECK(entry.at("railings").empty());
    CHECK(entry.at("problems").empty());

    const auto list = sample.run({"deck", "list"});
    REQUIRE(list.exitCode == kExitOk);
    CHECK(list.answer.at("result").at("decks").size() == 1);
    CHECK(list.answer.at("result").at("decks").at(0).at("id") == "dk1");
}

TEST_CASE("deck add takes the points as one quoted value too", "[cli][deck]") {
    Sample sample("deck-add-quoted");
    const auto added = sample.run({"deck", "add", "--points", "-2,0 0,0 0,-1.5", "--skirt", "off"});
    INFO(added.text);
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("result").at("outline").size() == 3);
    CHECK(added.answer.at("result").at("outline").at(0) == nlohmann::json::array({-2.0, 0.0}));
    CHECK(added.answer.at("result").at("skirt") == false);
    CHECK_THAT(added.answer.at("result").at("area").get<double>(), WithinAbs(1.5, 1e-6));
}

TEST_CASE("a deck inside the walls is added with a warning", "[cli][deck]") {
    Sample sample("deck-inside");
    sample.drawRoomSquare();
    const auto added = sample.run({"deck", "add", "--points", "2,4", "4,4", "4,6", "2,6"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& problems = added.answer.at("result").at("problems");
    REQUIRE(problems.size() == 1);
    CHECK(problems.at(0).at("code") == "deck_inside_building");
    CHECK(problems.at(0).at("severity") == "warning");
    CHECK(problems.at(0).at("message").get<std::string>().find("dk1") != std::string::npos);
}

TEST_CASE("deck add refuses bad values and changes nothing", "[cli][deck]") {
    Sample sample("deck-bad");
    const auto before = readFile(sample.folder / "plan.json");
    CHECK(errorCode(sample.run({"deck", "add", "--points", "0,0", "2,0"})) == "invalid_value");
    CHECK(errorCode(sample.run({"deck", "add", "--points", "0,0", "2,0", "2,2", "--top", "20"})) == "invalid_value");
    CHECK(errorCode(sample.run({"deck", "add", "--points", "0,0", "2,0", "2,2", "--thickness", "0"})) ==
          "invalid_value");
    CHECK(errorCode(sample.run({"deck", "add", "--floor", "f9", "--points", "0,0", "2,0", "2,2"})) == "not_found");
    const auto badPoint = sample.run({"deck", "add", "--points", "0,0", "two,0", "2,2"});
    CHECK(badPoint.exitCode == kExitBadArguments);
    CHECK(errorCode(badPoint) == "bad_arguments");
    CHECK(sample.run({"deck", "add", "--top", "0.5"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"deck", "add", "--points", "0,0", "2,0", "2,2", "--skirt", "maybe"}).exitCode ==
          kExitBadArguments);
    CHECK(readFile(sample.folder / "plan.json") == before);
    CHECK(sample.run({"deck", "list"}).answer.at("result").at("decks").empty());
}

TEST_CASE("deck set changes what was given and refuses an empty change", "[cli][deck]") {
    Sample sample("deck-set");
    REQUIRE(sample.run({"deck", "add", "--points", "6,3", "8,3", "8,5", "6,5"}).exitCode == kExitOk);
    const auto set = sample.run({"deck", "set", "dk1", "--top", "0.9", "--skirt", "off", "--thickness", "0.2"});
    INFO(set.text);
    REQUIRE(set.exitCode == kExitOk);
    const auto& entry = set.answer.at("result");
    CHECK_THAT(entry.at("top").get<double>(), WithinAbs(0.9, 1e-9));
    CHECK_THAT(entry.at("thickness").get<double>(), WithinAbs(0.2, 1e-9));
    CHECK(entry.at("skirt") == false);
    CHECK(entry.at("outline").size() == 4);

    const auto moved = sample.run({"deck", "set", "dk1", "--points", "6,3", "9,3", "9,6"});
    REQUIRE(moved.exitCode == kExitOk);
    CHECK(moved.answer.at("result").at("outline").size() == 3);
    CHECK_THAT(moved.answer.at("result").at("top").get<double>(), WithinAbs(0.9, 1e-9));

    const auto before = readFile(sample.folder / "plan.json");
    CHECK(sample.run({"deck", "set", "dk1"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"deck", "set", "dk9", "--top", "1"})) == "not_found");
    CHECK(errorCode(sample.run({"deck", "set", "dk1", "--thickness", "2"})) == "invalid_value");
    CHECK(errorCode(sample.run({"deck", "set", "dk1", "--points", "6,3", "9,3"})) == "invalid_value");
    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("deck remove lists the railings that stood on it and keeps them", "[cli][deck]") {
    Sample sample("deck-remove");
    REQUIRE(sample.run({"deck", "add", "--points", "6,3", "8,3", "8,5", "6,5"}).exitCode == kExitOk);
    addRailingOnDeck(sample);
    CHECK(ids(sample.run({"deck", "list"}).answer.at("result").at("decks").at(0).at("railings")) ==
          std::vector<std::string>{"rl1"});

    CHECK(errorCode(sample.run({"deck", "remove", "dk9"})) == "not_found");
    const auto removed = sample.run({"deck", "remove", "dk1"});
    INFO(removed.text);
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "dk1");
    CHECK(ids(removed.answer.at("result").at("unhosted_railings")) == std::vector<std::string>{"rl1"});
    CHECK(sample.run({"deck", "list"}).answer.at("result").at("decks").empty());
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    REQUIRE(plan.at("floors").at(0).at("railings").size() == 1);
    CHECK(plan.at("floors").at(0).at("railings").at(0).at("host").is_null());
}

TEST_CASE("deck list filters by floor", "[cli][deck]") {
    Sample sample("deck-list");
    REQUIRE(sample.run({"floor", "add"}).exitCode == kExitOk);
    REQUIRE(sample.run({"deck", "add", "--points", "6,3", "8,3", "8,5"}).exitCode == kExitOk);
    REQUIRE(sample.run({"deck", "add", "--floor", "f2", "--points", "6,3", "8,3", "8,5"}).exitCode == kExitOk);
    CHECK(sample.run({"deck", "list"}).answer.at("result").at("decks").size() == 2);
    const auto second = sample.run({"deck", "list", "--floor", "f2"});
    REQUIRE(second.exitCode == kExitOk);
    REQUIRE(second.answer.at("result").at("decks").size() == 1);
    CHECK(second.answer.at("result").at("decks").at(0).at("floor") == "f2");
    CHECK(errorCode(sample.run({"deck", "list", "--floor", "f9"})) == "not_found");
}

TEST_CASE("material set and material list take a deck and its skirt", "[cli][deck][material]") {
    plynth::cli::testing::MaterialLibrary library("deck-material-lib");
    Sample sample("deck-material");
    REQUIRE(sample.run({"deck", "add", "--points", "6,3", "8,3", "8,5", "6,5"}).exitCode == kExitOk);

    const auto deck = sample.run({"material", "set", "dk1", "oak_planks"});
    INFO(deck.text);
    REQUIRE(deck.exitCode == kExitOk);
    CHECK(deck.answer.at("result").at("material") == "oak_planks");
    CHECK(deck.answer.at("result").at("previous").is_null());
    CHECK(deck.answer.at("result").at("resolved").at("origin") == "deck");

    const auto skirt = sample.run({"material", "set", "dk1.skirt", "red_brick"});
    INFO(skirt.text);
    REQUIRE(skirt.exitCode == kExitOk);
    CHECK(skirt.answer.at("result").at("resolved").at("material") == "red_brick");
    CHECK(skirt.answer.at("result").at("resolved").at("origin") == "deck");

    const auto entry = sample.run({"deck", "list"}).answer.at("result").at("decks").at(0);
    CHECK(entry.at("material") == "oak_planks");
    CHECK(entry.at("skirt_material") == "red_brick");
    CHECK_THAT(entry.at("top").get<double>(), WithinAbs(0.6, 1e-9));
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK(plan.at("floors").at(0).at("rooms").empty());

    const auto list = sample.run({"material", "list"});
    REQUIRE(list.exitCode == kExitOk);
    const auto& decks = list.answer.at("result").at("decks");
    REQUIRE(decks.size() == 1);
    CHECK(decks.at(0).at("id") == "dk1");
    CHECK(decks.at(0).at("floor") == "f1");
    CHECK(decks.at(0).at("material").at("material") == "oak_planks");
    CHECK(decks.at(0).at("skirt").at("material") == "red_brick");

    const auto cleared = sample.run({"material", "set", "dk1.skirt", "none"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK(cleared.answer.at("result").at("previous") == "red_brick");
    CHECK(sample.run({"deck", "list"}).answer.at("result").at("decks").at(0).at("skirt_material").is_null());

    const auto before = readFile(sample.folder / "plan.json");
    CHECK(errorCode(sample.run({"material", "set", "dk9", "oak_planks"})) == "not_found");
    CHECK(errorCode(sample.run({"material", "set", "dk9.skirt", "oak_planks"})) == "not_found");
    CHECK(readFile(sample.folder / "plan.json") == before);
}

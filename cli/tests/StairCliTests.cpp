#include "MaterialLibrary.h"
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
using plynth::cli::testing::MaterialLibrary;
using plynth::cli::testing::readFile;
using plynth::cli::testing::runChecked;
using plynth::cli::testing::Sample;

TEST_CASE("stair add on a floor with a floor above gives the worked out values", "[cli][stair]") {
    Sample sample("stair-add");
    REQUIRE(sample.run({"floor", "add"}).exitCode == kExitOk);
    const auto added = sample.run({"stair", "add", "--floor", "f1", "--x", "1", "--y", "1"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& entry = added.answer.at("result");
    CHECK(entry.at("id") == "s1");
    CHECK(entry.at("floor") == "f1");
    CHECK(entry.at("to_floor") == "f2");
    CHECK(entry.at("type") == "straight");
    CHECK(entry.at("riser_count") == 17);
    CHECK_THAT(entry.at("rise").get<double>(), WithinAbs(3.2, 1e-9));
    CHECK_THAT(entry.at("riser").get<double>(), WithinAbs(3.2 / 17.0, 1e-5));
    CHECK_THAT(entry.at("length").get<double>(), WithinAbs(4.32, 1e-3));
    CHECK(entry.at("footprint").size() >= 4);
    CHECK(entry.at("arrival").size() == 2);
    CHECK(entry.at("material").is_null());

    const auto list = sample.run({"stair", "list"});
    REQUIRE(list.exitCode == kExitOk);
    CHECK(list.answer.at("result").at("stairs").size() == 1);
    CHECK(sample.run({"stair", "list", "--floor", "f2"}).answer.at("result").at("stairs").empty());
    CHECK(errorCode(sample.run({"stair", "list", "--floor", "f9"})) == "not_found");
    CHECK(sample.run({"floor", "list"}).answer.at("result").at("floors").at(0).at("stairs").at(0) == "s1");
}

TEST_CASE("stair add on the top floor is refused", "[cli][stair]") {
    Sample sample("stair-top");
    const auto before = readFile(sample.folder / "plan.json");
    const auto refused = sample.run({"stair", "add", "--x", "1", "--y", "1"});
    CHECK(refused.exitCode == kExitFailed);
    CHECK(errorCode(refused) == "invalid_value");
    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("stair add refuses bad values and missing positions", "[cli][stair]") {
    Sample sample("stair-bad");
    REQUIRE(sample.run({"floor", "add"}).exitCode == kExitOk);
    const auto before = readFile(sample.folder / "plan.json");
    CHECK(errorCode(sample.run({"stair", "add", "--x", "1", "--y", "1", "--width", "0.3"})) == "invalid_value");
    CHECK(errorCode(sample.run({"stair", "add", "--x", "1", "--y", "1", "--type", "ladder"})) == "invalid_value");
    CHECK(errorCode(sample.run({"stair", "add", "--floor", "f9", "--x", "1", "--y", "1"})) == "not_found");
    CHECK(sample.run({"stair", "add", "--x", "1"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"stair", "add", "--x", "1", "--y", "1", "--turn", "up"}).exitCode == kExitBadArguments);
    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("stair set changes the type and turn and refuses an empty change", "[cli][stair]") {
    Sample sample("stair-set");
    REQUIRE(sample.run({"floor", "add"}).exitCode == kExitOk);
    REQUIRE(sample.run({"stair", "add", "--x", "1", "--y", "1"}).exitCode == kExitOk);
    const auto set = sample.run({"stair", "set", "s1", "--type", "spiral", "--turn", "left", "--x", "2"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("type") == "spiral");
    CHECK(set.answer.at("result").at("turn") == "left");
    CHECK(set.answer.at("result").at("x") == 2.0);
    CHECK(set.answer.at("result").at("y") == 1.0);

    const auto before = readFile(sample.folder / "plan.json");
    CHECK(sample.run({"stair", "set", "s1"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"stair", "set", "s9", "--x", "1"})) == "not_found");
    CHECK(errorCode(sample.run({"stair", "set", "s1", "--width", "9"})) == "invalid_value");
    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("stair remove removes and stair types lists the four types", "[cli][stair]") {
    Sample sample("stair-remove");
    REQUIRE(sample.run({"floor", "add"}).exitCode == kExitOk);
    REQUIRE(sample.run({"stair", "add", "--x", "1", "--y", "1"}).exitCode == kExitOk);
    CHECK(errorCode(sample.run({"stair", "remove", "s9"})) == "not_found");
    const auto removed = sample.run({"stair", "remove", "s1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "s1");
    CHECK(sample.run({"stair", "list"}).answer.at("result").at("stairs").empty());

    const auto types = runChecked({"stair", "types"});
    REQUIRE(types.exitCode == kExitOk);
    std::vector<std::string> names;
    for (const auto& type : types.answer.at("result").at("types")) {
        const std::string id = type.at("id").get<std::string>();
        CHECK(type.at("uses_turn").is_boolean());
        CHECK(type.at("name").is_string());
        // Types a test registered for itself are left out.
        if (id.rfind("test_", 0) != 0) {
            names.push_back(id);
        }
    }
    CHECK(names == std::vector<std::string>{"straight", "l_shape", "u_shape", "spiral", "ramp"});
}

TEST_CASE("item, wall, point, room and opening remove refuse a stair id and name stair remove", "[cli][stair]") {
    Sample sample("stair-wrong-remove");
    REQUIRE(sample.run({"floor", "add"}).exitCode == kExitOk);
    REQUIRE(sample.run({"stair", "add", "--x", "1", "--y", "1"}).exitCode == kExitOk);
    const auto before = readFile(sample.folder / "plan.json");
    for (const char* group : {"item", "wall", "point", "room", "opening"}) {
        const auto refused = sample.run({group, "remove", "s1"});
        INFO(group);
        CHECK(refused.exitCode == kExitFailed);
        CHECK(errorCode(refused) == "invalid_value");
        const std::string message = refused.answer.at("error").at("message").get<std::string>();
        CHECK(message.find("a stair") != std::string::npos);
        CHECK(message.find("stair remove") != std::string::npos);
        CHECK(readFile(sample.folder / "plan.json") == before);
    }
    CHECK(sample.run({"stair", "list"}).answer.at("result").at("stairs").size() == 1);
}

TEST_CASE("a stair takes a material through stair add, stair set and material set", "[cli][stair]") {
    MaterialLibrary library("stair-material");
    Sample sample("stair-material-project");
    REQUIRE(sample.run({"floor", "add"}).exitCode == kExitOk);
    REQUIRE(sample.run({"stair", "add", "--x", "1", "--y", "1"}).exitCode == kExitOk);

    const auto set = sample.run({"material", "set", "s1", "grey_tile"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("material") == "grey_tile");
    CHECK(set.answer.at("result").at("resolved").at("origin") == "stair");
    CHECK(sample.run({"stair", "list"}).answer.at("result").at("stairs").at(0).at("material") == "grey_tile");

    const auto cleared = sample.run({"stair", "set", "s1", "--material", "none"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK(cleared.answer.at("result").at("material").is_null());
    CHECK(sample.run({"stair", "set", "s1", "--material", "red_brick"}).answer.at("result").at("material") ==
          "red_brick");
    CHECK(errorCode(sample.run({"stair", "set", "s1", "--material", "nothing_here"})) == "not_found");
    CHECK(errorCode(sample.run({"material", "set", "s9", "grey_tile"})) == "not_found");
    const auto added = sample.run({"stair", "add", "--x", "5", "--y", "1", "--material", "oak_planks"});
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("result").at("material") == "oak_planks");
}

TEST_CASE("help lists the floor and stair commands", "[cli][stair]") {
    const auto outcome = runChecked({"help"});
    std::vector<std::string> names;
    for (const auto& command : outcome.answer.at("result").at("commands")) {
        names.push_back(command.at("command").get<std::string>());
    }
    for (const char* name : {"floor add", "floor remove", "floor copy", "floor list", "floor set", "stair add", "stair set",
                             "stair remove", "stair list", "stair types"}) {
        CHECK(std::ranges::find(names, name) != names.end());
    }
}

TEST_CASE("outside steps need no floor above and arrive on no floor", "[cli][stair][outside]") {
    Sample sample("stair-outside");
    const auto added = sample.run({"stair", "add", "--x", "6.5", "--y", "5.5", "--rise", "0.6", "--width", "1.2"});
    INFO(added.text);
    REQUIRE(added.exitCode == kExitOk);
    const auto& entry = added.answer.at("result");
    CHECK(entry.at("id") == "s1");
    CHECK(entry.at("outside") == true);
    CHECK(entry.at("to_floor").is_null());
    CHECK(entry.at("cheeks") == false);
    CHECK(entry.at("railing") == true);
    CHECK_THAT(entry.at("rise").get<double>(), WithinAbs(0.6, 1e-9));
    CHECK(entry.at("riser_count") == 4);
    CHECK_THAT(entry.at("riser").get<double>(), WithinAbs(0.15, 1e-5));
    CHECK(entry.at("arrival").size() == 2);
    CHECK(entry.at("problems").empty());
}

TEST_CASE("outside steps refuse a rise out of range or not a number", "[cli][stair][outside]") {
    Sample sample("stair-outside-bad");
    const auto before = readFile(sample.folder / "plan.json");
    CHECK(errorCode(sample.run({"stair", "add", "--x", "1", "--y", "1", "--rise", "0.05"})) == "invalid_value");
    CHECK(errorCode(sample.run({"stair", "add", "--x", "1", "--y", "1", "--rise", "7"})) == "invalid_value");
    const auto word = sample.run({"stair", "add", "--x", "1", "--y", "1", "--rise", "high"});
    CHECK(word.exitCode == kExitBadArguments);
    CHECK(errorCode(word) == "bad_arguments");
    CHECK(sample.run({"stair", "add", "--x", "1", "--y", "1", "--rise", "0.6", "--cheeks", "yes"}).exitCode ==
          kExitBadArguments);
    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("outside steps that miss the deck top warn until the rise matches", "[cli][stair][outside]") {
    Sample sample("stair-outside-deck");
    REQUIRE(sample.run({"deck", "add", "--points", "6,6", "7,6", "7,8", "6,8", "--top", "0.6"}).exitCode == kExitOk);
    const auto low = sample.run({"stair", "add", "--x", "6.5", "--y", "5.5", "--rise", "0.45"});
    INFO(low.text);
    REQUIRE(low.exitCode == kExitOk);
    const auto& problems = low.answer.at("result").at("problems");
    REQUIRE(problems.size() == 1);
    CHECK(problems.at(0).at("code") == "stair_rise_mismatch");
    CHECK(problems.at(0).at("severity") == "warning");
    CHECK(problems.at(0).at("message").get<std::string>().find("dk1") != std::string::npos);

    const auto matched = sample.run({"stair", "set", "s1", "--rise", "0.6"});
    REQUIRE(matched.exitCode == kExitOk);
    CHECK_THAT(matched.answer.at("result").at("rise").get<double>(), WithinAbs(0.6, 1e-9));
    CHECK(matched.answer.at("result").at("problems").empty());
}

TEST_CASE("outside steps on an upper floor outside its walls do not reach the ground", "[cli][stair][outside]") {
    Sample sample("stair-outside-upper");
    REQUIRE(sample.run({"floor", "add"}).exitCode == kExitOk);
    const auto added = sample.run({"stair", "add", "--floor", "f2", "--x", "3", "--y", "3", "--rise", "0.6"});
    INFO(added.text);
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("result").at("to_floor").is_null());
    std::vector<std::string> codes;
    for (const auto& problem : added.answer.at("result").at("problems")) {
        codes.push_back(problem.at("code").get<std::string>());
    }
    CHECK(std::ranges::find(codes, "stair_off_ground") != codes.end());

    const auto ground = sample.run({"stair", "add", "--floor", "f1", "--x", "3", "--y", "3", "--rise", "0.6"});
    REQUIRE(ground.exitCode == kExitOk);
    CHECK(ground.answer.at("result").at("to_floor").is_null());
    const auto inside = sample.run({"stair", "set", "s2", "--rise", "none"});
    REQUIRE(inside.exitCode == kExitOk);
    CHECK(inside.answer.at("result").at("outside") == false);
    CHECK(inside.answer.at("result").at("to_floor") == "f2");
}

TEST_CASE("stair cheeks and railing switch on and off, and cheeks warn off a straight flight", "[cli][stair][outside]") {
    Sample sample("stair-outside-cheeks");
    const auto added =
        sample.run({"stair", "add", "--x", "3", "--y", "3", "--rise", "0.6", "--cheeks", "on", "--railing", "off"});
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("result").at("cheeks") == true);
    CHECK(added.answer.at("result").at("railing") == false);
    CHECK(added.answer.at("result").at("problems").empty());

    const auto spiral = sample.run({"stair", "set", "s1", "--type", "spiral"});
    INFO(spiral.text);
    REQUIRE(spiral.exitCode == kExitOk);
    const auto& problems = spiral.answer.at("result").at("problems");
    REQUIRE(problems.size() == 1);
    CHECK(problems.at(0).at("code") == "stair_cheeks_not_straight");
    CHECK(problems.at(0).at("severity") == "warning");

    const auto plain = sample.run({"stair", "set", "s1", "--cheeks", "off", "--railing", "on"});
    REQUIRE(plain.exitCode == kExitOk);
    CHECK(plain.answer.at("result").at("cheeks") == false);
    CHECK(plain.answer.at("result").at("railing") == true);
    CHECK(plain.answer.at("result").at("problems").empty());
}

TEST_CASE("help lists the deck commands", "[cli][deck]") {
    const auto outcome = runChecked({"help"});
    std::vector<std::string> names;
    for (const auto& command : outcome.answer.at("result").at("commands")) {
        names.push_back(command.at("command").get<std::string>());
    }
    for (const char* name : {"deck add", "deck set", "deck remove", "deck list"}) {
        CHECK(std::ranges::find(names, name) != names.end());
    }
}

TEST_CASE("stair add and set take the floor reached and the landings", "[cli][stair][floors]") {
    Sample sample("stair-reach");
    REQUIRE(sample.run({"floor", "add"}).exitCode == kExitOk);
    REQUIRE(sample.run({"floor", "add"}).exitCode == kExitOk);
    const auto plain = sample.run({"stair", "add", "--floor", "f1", "--x", "1", "--y", "1"});
    REQUIRE(plain.exitCode == kExitOk);
    CHECK_FALSE(plain.answer.at("result").contains("reaches_floor"));
    CHECK_FALSE(plain.answer.at("result").contains("landing_end"));

    const auto added = sample.run({"stair", "add", "--floor", "f1", "--x", "3", "--y", "1", "--to-floor", "f3",
                                   "--landing-start", "0.8", "--landing-end", "1.2"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& entry = added.answer.at("result");
    CHECK(entry.at("reaches_floor") == "f3");
    CHECK(entry.at("flight_floors").size() == 1);
    CHECK(entry.at("flight_floors").at(0) == "f2");
    CHECK_THAT(entry.at("landing_start").get<double>(), WithinAbs(0.8, 1e-9));
    CHECK_THAT(entry.at("landing_end").get<double>(), WithinAbs(1.2, 1e-9));

    const auto cleared = sample.run({"stair", "set", "s2", "--to-floor", "none", "--landing-end", "none"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK_FALSE(cleared.answer.at("result").contains("reaches_floor"));
    CHECK_FALSE(cleared.answer.at("result").contains("landing_end"));
    CHECK(cleared.answer.at("result").contains("landing_start"));
}

TEST_CASE("stair add refuses a floor that is missing or not above and bad landings", "[cli][stair][floors]") {
    Sample sample("stair-reach-bad");
    REQUIRE(sample.run({"floor", "add"}).exitCode == kExitOk);
    REQUIRE(sample.run({"floor", "add"}).exitCode == kExitOk);
    const auto before = readFile(sample.folder / "plan.json");
    CHECK(errorCode(sample.run({"stair", "add", "--x", "1", "--y", "1", "--to-floor", "f9"})) == "not_found");
    CHECK(errorCode(sample.run({"stair", "add", "--floor", "f2", "--x", "1", "--y", "1", "--to-floor", "f1"})) ==
          "invalid_value");
    CHECK(errorCode(sample.run({"stair", "add", "--x", "1", "--y", "1", "--landing-end", "0.2"})) == "invalid_value");
    CHECK(errorCode(sample.run({"stair", "add", "--x", "1", "--y", "1", "--type", "spiral", "--landing-end", "1"})) ==
          "invalid_value");
    CHECK(sample.run({"stair", "add", "--x", "1", "--y", "1", "--landing-end", "wide"}).exitCode ==
          kExitBadArguments);
    CHECK(readFile(sample.folder / "plan.json") == before);
}

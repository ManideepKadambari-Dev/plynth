#include "MaterialLibrary.h"
#include "SampleProject.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace plynth::cli;
using namespace plynth::cli::testing;
using Catch::Matchers::WithinAbs;

namespace {

// The codes of the problems of a build --check answer.
std::vector<std::string> checkCodes(const Outcome& outcome) {
    std::vector<std::string> codes;
    for (const auto& problem : outcome.answer.at("result").at("problems")) {
        codes.push_back(problem.at("code").get<std::string>());
    }
    return codes;
}

// The object of the first problem with a code in a build --check answer, empty when there is none.
std::string problemObject(const Outcome& outcome, const std::string& code) {
    for (const auto& problem : outcome.answer.at("result").at("problems")) {
        if (problem.at("code") == code) {
            return problem.at("object").is_null() ? std::string() : problem.at("object").get<std::string>();
        }
    }
    return {};
}

// The codes of the warnings of an answer.
std::vector<std::string> warningCodes(const Outcome& outcome) {
    std::vector<std::string> codes;
    if (outcome.answer.contains("warnings")) {
        for (const auto& warning : outcome.answer.at("warnings")) {
            codes.push_back(warning.at("code").get<std::string>());
        }
    }
    return codes;
}

// Says whether a list holds a code.
bool has(const std::vector<std::string>& codes, const std::string& code) {
    return std::ranges::find(codes, code) != codes.end();
}

// Runs build --check on the sample with a Blender that does not exist.
Outcome buildCheck(const Sample& sample) {
    return sample.run({"build", "--check", "--blender", utf8(sample.temp.path() / "none.exe")});
}

}

TEST_CASE("cladding add covers a whole face by default and resolves inside and outside", "[cli][cladding]") {
    MaterialLibrary library("cladding-add-lib");
    Sample sample("cladding-add");
    sample.drawRoomSquare();

    const auto outside = sample.run({"cladding", "add", "--wall", "w1", "--side", "outside", "--material", "red_brick"});
    REQUIRE(outside.exitCode == kExitOk);
    CHECK(outside.answer.at("command") == "cladding add");
    const auto& zone = outside.answer.at("result");
    CHECK(zone.at("id") == "cz1");
    CHECK(zone.at("floor") == "f1");
    CHECK(zone.at("wall") == "w1");
    CHECK(zone.at("side") == "left");
    CHECK(zone.at("faces") == "outside");
    CHECK(zone.at("room").is_null());
    CHECK(zone.at("start") == 0.0);
    CHECK_THAT(zone.at("end").get<double>(), WithinAbs(4.0, 1e-9));
    CHECK(zone.at("bottom") == 0.0);
    CHECK_THAT(zone.at("top").get<double>(), WithinAbs(3.0, 1e-9));
    CHECK(zone.at("depth") == 0.02);
    CHECK(zone.at("material") == "red_brick");
    CHECK(warningCodes(outside).empty());

    const auto inside = sample.run({"cladding", "add", "--wall", "w1", "--side", "inside", "--from", "1", "--to", "3",
                                    "--bottom", "0.9", "--top", "2.1", "--depth", "0.03", "--material", "oak_planks"});
    REQUIRE(inside.exitCode == kExitOk);
    const auto& inner = inside.answer.at("result");
    CHECK(inner.at("id") == "cz2");
    CHECK(inner.at("side") == "right");
    CHECK(inner.at("faces") == "inside");
    CHECK(inner.at("room") == "r1");
    CHECK(inner.at("start") == 1.0);
    CHECK(inner.at("end") == 3.0);
    CHECK(inner.at("bottom") == 0.9);
    CHECK(inner.at("top") == 2.1);
    CHECK(inner.at("depth") == 0.03);

    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    const auto& saved = plan.at("floors").at(0).at("walls").at(0).at("cladding");
    REQUIRE(saved.size() == 2);
    CHECK(saved.at(0).at("id") == "cz1");
    CHECK(saved.at(0).at("side") == "left");
    CHECK(saved.at(1).at("side") == "right");
    CHECK(saved.at(1).at("material") == "oak_planks");
}

TEST_CASE("cladding list, set and remove work on a zone and answer with its entry", "[cli][cladding]") {
    MaterialLibrary library("cladding-edit-lib");
    Sample sample("cladding-edit");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"cladding", "add", "--wall", "w1", "--side", "left", "--material", "red_brick"}).exitCode ==
            kExitOk);
    REQUIRE(sample.run({"cladding", "add", "--wall", "w2", "--side", "outside", "--material", "stone_wall"})
                .exitCode == kExitOk);

    const auto all = sample.run({"cladding", "list"});
    REQUIRE(all.exitCode == kExitOk);
    CHECK(all.answer.at("result").at("floor") == "f1");
    REQUIRE(all.answer.at("result").at("cladding").size() == 2);
    const auto one = sample.run({"cladding", "list", "--wall", "w2"});
    REQUIRE(one.answer.at("result").at("cladding").size() == 1);
    CHECK(one.answer.at("result").at("cladding").at(0).at("id") == "cz2");
    CHECK(errorCode(sample.run({"cladding", "list", "--wall", "w99"})) == "not_found");

    const auto set = sample.run({"cladding", "set", "cz1", "--from", "1", "--to", "2.5", "--material", "grey_tile"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("command") == "cladding set");
    const auto& zone = set.answer.at("result");
    CHECK(zone.at("start") == 1.0);
    CHECK(zone.at("end") == 2.5);
    CHECK(zone.at("material") == "grey_tile");
    CHECK(zone.at("side") == "left");
    CHECK_THAT(zone.at("top").get<double>(), WithinAbs(3.0, 1e-9));

    const auto flipped = sample.run({"cladding", "set", "cz1", "--side", "inside"});
    REQUIRE(flipped.exitCode == kExitOk);
    CHECK(flipped.answer.at("result").at("side") == "right");
    CHECK(flipped.answer.at("result").at("room") == "r1");

    const auto removed = sample.run({"cladding", "remove", "cz1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "cz1");
    CHECK(sample.run({"cladding", "list", "--wall", "w1"}).answer.at("result").at("cladding").empty());
    CHECK(errorCode(sample.run({"cladding", "remove", "cz1"})) == "not_found");
}

TEST_CASE("cladding commands refuse what is wrong and change nothing", "[cli][cladding]") {
    MaterialLibrary library("cladding-refuse-lib");
    Sample sample("cladding-refuse");
    sample.drawRoomSquare();
    REQUIRE(sample.draw({"--from-x", "8", "--from-y", "1", "--to-x", "10", "--to-y", "1"}).exitCode == kExitOk);
    REQUIRE(sample.run({"cladding", "add", "--wall", "w1", "--side", "outside", "--to", "2", "--material",
                        "red_brick"})
                .exitCode == kExitOk);
    const auto before = readFile(sample.folder / "plan.json");

    const auto unknownWall = sample.run({"cladding", "add", "--wall", "w99", "--side", "left", "--material", "red_brick"});
    CHECK(unknownWall.exitCode == kExitFailed);
    CHECK(errorCode(unknownWall) == "not_found");

    const auto noRoom = sample.run({"cladding", "add", "--wall", "w5", "--side", "inside", "--material", "red_brick"});
    CHECK(errorCode(noRoom) == "invalid_value");
    CHECK(noRoom.answer.at("error").at("message").get<std::string>().find("left or right") != std::string::npos);

    const auto unknownMaterial =
        sample.run({"cladding", "add", "--wall", "w2", "--side", "outside", "--material", "gold_leaf"});
    CHECK(errorCode(unknownMaterial) == "not_found");

    const auto overlap = sample.run({"cladding", "add", "--wall", "w1", "--side", "outside", "--from", "1", "--material",
                                     "stone_wall"});
    CHECK(errorCode(overlap) == "invalid_value");
    CHECK(overlap.answer.at("error").at("message").get<std::string>().find("cz1") != std::string::npos);

    CHECK(errorCode(sample.run({"cladding", "add", "--wall", "w2", "--side", "outside", "--depth", "0.5",
                                "--material", "red_brick"})) == "invalid_value");
    CHECK(errorCode(sample.run({"cladding", "add", "--wall", "w2", "--side", "outside", "--from", "3", "--to", "1",
                                "--material", "red_brick"})) == "invalid_value");
    CHECK(errorCode(sample.run({"cladding", "set", "cz1", "--top", "-1"})) == "invalid_value");
    CHECK(errorCode(sample.run({"cladding", "set", "cz9", "--top", "1"})) == "not_found");

    const auto noSide = sample.run({"cladding", "add", "--wall", "w2", "--material", "red_brick"});
    CHECK(noSide.exitCode == kExitBadArguments);
    const auto badSide = sample.run({"cladding", "add", "--wall", "w2", "--side", "up", "--material", "red_brick"});
    CHECK(badSide.exitCode == kExitBadArguments);
    const auto nothing = sample.run({"cladding", "set", "cz1"});
    CHECK(nothing.exitCode == kExitBadArguments);
    CHECK(errorCode(nothing) == "bad_arguments");

    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("cladding past the top of its wall is kept with a warning and build --check reports it",
          "[cli][cladding][build]") {
    MaterialLibrary library("cladding-cut-lib");
    Sample sample("cladding-cut");
    sample.drawRoomSquare();
    const auto added = sample.run({"cladding", "add", "--wall", "w2", "--side", "outside", "--top", "4", "--material",
                                   "red_brick"});
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("result").at("top") == 4.0);
    CHECK(has(warningCodes(added), "cladding_outside_wall"));

    const auto check = buildCheck(sample);
    REQUIRE(check.exitCode == kExitOk);
    CHECK(has(checkCodes(check), "cladding_outside_wall"));
    CHECK(problemObject(check, "cladding_outside_wall") == "cz1");
}

TEST_CASE("opening set --fill sets, checks and clears the fill of an opening", "[cli][opening][fill]") {
    Sample sample("opening-fill");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"opening", "add", "--wall", "w2", "--offset", "2", "--type", "door"}).exitCode == kExitOk);

    const auto fresh = sample.run({"opening", "list"}).answer.at("result").at("openings").at(0);
    CHECK(fresh.at("fill").is_null());
    CHECK(fresh.at("corner_glass").empty());

    const auto sliding = sample.run({"opening", "set", "o1", "--fill", "sliding_door"});
    REQUIRE(sliding.exitCode == kExitOk);
    CHECK(sliding.answer.at("result").at("fill") == "sliding_door");
    const auto before = readFile(sample.folder / "plan.json");

    const auto wrongType = sample.run({"opening", "set", "o1", "--fill", "glass_wall"});
    CHECK(wrongType.exitCode == kExitFailed);
    CHECK(errorCode(wrongType) == "invalid_value");
    const auto unknown = sample.run({"opening", "set", "o1", "--fill", "spinning"});
    CHECK(errorCode(unknown) == "not_found");
    CHECK(readFile(sample.folder / "plan.json") == before);

    const auto cleared = sample.run({"opening", "set", "o1", "--fill", "none"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK(cleared.answer.at("result").at("fill").is_null());

    const auto both = sample.run({"opening", "set", "o1", "--type", "window", "--fill", "fixed_window"});
    REQUIRE(both.exitCode == kExitOk);
    CHECK(both.answer.at("result").at("type") == "window");
    CHECK(both.answer.at("result").at("fill") == "fixed_window");

    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK(plan.at("floors").at(0).at("openings").at(0).at("fill") == "fixed_window");
}

TEST_CASE("opening add --fill sets and checks the fill as it adds", "[cli][opening][fill]") {
    Sample sample("opening-add-fill");
    sample.drawRoomSquare();

    const auto double_ = sample.run({"opening", "add", "--wall", "w2", "--offset", "2", "--type", "door", "--fill", "double_door"});
    REQUIRE(double_.exitCode == kExitOk);
    CHECK(double_.answer.at("result").at("fill") == "double_door");
    const auto before = readFile(sample.folder / "plan.json");

    const auto wrongType = sample.run({"opening", "add", "--wall", "w3", "--offset", "2", "--type", "door", "--fill", "glass_wall"});
    CHECK(wrongType.exitCode == kExitFailed);
    CHECK(errorCode(wrongType) == "invalid_value");
    const auto unknown = sample.run({"opening", "add", "--wall", "w3", "--offset", "2", "--fill", "spinning"});
    CHECK(errorCode(unknown) == "not_found");
    CHECK(readFile(sample.folder / "plan.json") == before);

    const auto none = sample.run({"opening", "add", "--wall", "w3", "--offset", "2", "--type", "window", "--fill", "none"});
    REQUIRE(none.exitCode == kExitOk);
    CHECK(none.answer.at("result").at("fill").is_null());
}

TEST_CASE("opening fills lists the registered fills and the types they fit", "[cli][opening][fill]") {
    TempFolder temp("opening-fills");
    const auto outcome = runChecked({"opening", "fills"}, temp.path());
    REQUIRE(outcome.exitCode == kExitOk);
    bool sliding = false;
    bool glass = false;
    for (const auto& fill : outcome.answer.at("result").at("fills")) {
        if (fill.at("id") == "sliding_door") {
            sliding = true;
            CHECK(fill.at("name") == "Sliding door");
            CHECK(ids(fill.at("types")) == std::vector<std::string>{"door"});
            CHECK(fill.at("corner_glass") == false);
        }
        if (fill.at("id") == "glass_wall") {
            glass = true;
            CHECK(ids(fill.at("types")) == std::vector<std::string>{"window"});
            CHECK(fill.at("corner_glass") == true);
        }
    }
    CHECK(sliding);
    CHECK(glass);
}

TEST_CASE("build --check reports fill_unknown for a fill that no longer fits its type", "[cli][opening][build]") {
    Sample sample("fill-unknown");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"opening", "add", "--wall", "w3", "--offset", "2", "--type", "door"}).exitCode == kExitOk);
    REQUIRE(sample.run({"opening", "set", "o1", "--fill", "sliding_door"}).exitCode == kExitOk);
    const auto changed = sample.run({"opening", "set", "o1", "--type", "window"});
    REQUIRE(changed.exitCode == kExitOk);
    CHECK(changed.answer.at("result").at("fill") == "sliding_door");

    const auto check = buildCheck(sample);
    REQUIRE(check.exitCode == kExitOk);
    CHECK(has(checkCodes(check), "fill_unknown"));
    CHECK(problemObject(check, "fill_unknown") == "o1");
}

TEST_CASE("two glass walls at a corner show as corner glass, and differing heights are reported",
          "[cli][opening][build]") {
    Sample sample("corner-glass");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"opening", "add", "--wall", "w1", "--offset", "3.4", "--type", "window", "--width", "1",
                        "--sill", "0", "--height", "2"})
                .exitCode == kExitOk);
    REQUIRE(sample.run({"opening", "add", "--wall", "w2", "--offset", "0.6", "--type", "window", "--width", "1",
                        "--sill", "0", "--height", "2"})
                .exitCode == kExitOk);
    REQUIRE(sample.run({"opening", "set", "o1", "--fill", "glass_wall"}).exitCode == kExitOk);
    const auto second = sample.run({"opening", "set", "o2", "--fill", "glass_wall"});
    REQUIRE(second.exitCode == kExitOk);
    CHECK(ids(second.answer.at("result").at("corner_glass")) == std::vector<std::string>{"o1"});
    const auto first = sample.run({"opening", "list", "--wall", "w1"}).answer.at("result").at("openings").at(0);
    CHECK(ids(first.at("corner_glass")) == std::vector<std::string>{"o2"});
    CHECK_FALSE(has(checkCodes(buildCheck(sample)), "corner_glass_mismatch"));

    const auto lower = sample.run({"opening", "resize", "o2", "--height", "1.9"});
    REQUIRE(lower.exitCode == kExitOk);
    CHECK(lower.answer.at("result").at("corner_glass").empty());
    const auto check = buildCheck(sample);
    REQUIRE(check.exitCode == kExitOk);
    CHECK(has(checkCodes(check), "corner_glass_mismatch"));
    CHECK(problemObject(check, "corner_glass_mismatch") == "o1");
}

TEST_CASE("help lists the cladding commands and points to the louvers generator", "[cli][cladding]") {
    const auto outcome = runChecked({"help"});
    bool add = false;
    bool fill = false;
    for (const auto& command : outcome.answer.at("result").at("commands")) {
        if (command.at("command") == "cladding add") {
            add = true;
            CHECK(command.at("description").get<std::string>().find("place --generator louvers") != std::string::npos);
        }
        if (command.at("command") == "opening set") {
            for (const auto& option : command.at("options")) {
                fill = fill || option.at("name") == "--fill";
            }
        }
    }
    CHECK(add);
    CHECK(fill);
}

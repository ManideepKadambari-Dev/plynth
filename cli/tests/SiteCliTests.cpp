#include "MaterialLibrary.h"
#include "SampleProject.h"

#include <plynth/cli/Cli.h>
#include <plynth/cli/Words.h>
#include <plynth/core/EditSession.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <fstream>
#include <set>
#include <string>
#include <utility>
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

namespace {

// Plays the app: says this process has the project open with no unsaved changes.
void appOpens(const std::filesystem::path& folder) {
    plynth::AppState state;
    state.process = plynth::currentProcess();
    state.modified = false;
    state.updated = plynth::sessionNow();
    REQUIRE(plynth::writeAppState(folder, state).ok());
}

// The site part of the saved plan.
nlohmann::json savedSite(const Sample& sample) {
    return nlohmann::json::parse(readFile(sample.folder / "plan.json")).at("site");
}

// Adds the open fence sb1 from (6, -2) to (10, -2) to (10, -8): two straight pieces, 4 m and 6 m long.
void addCornerFence(const Sample& sample) {
    const auto added = sample.run({"site", "fence", "add", "--points", "6,-2", "10,-2", "10,-8"});
    REQUIRE(added.exitCode == kExitOk);
    REQUIRE(added.answer.at("result").at("id") == "sb1");
}

}

TEST_CASE("site surface add lays a path from an outline and saves it", "[cli][site]") {
    Sample sample("site-surface-add");
    const auto added = sample.run({"site", "surface", "add", "--points", "6,1", "9,1", "9,3", "6,3"});
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("command") == "site surface add");
    const auto& surface = added.answer.at("result");
    CHECK(surface.at("id") == "ss1");
    CHECK(surface.at("kind") == "path");
    REQUIRE(surface.at("outline").size() == 4);
    CHECK(surface.at("outline").at(1).at("x") == 9.0);
    CHECK(surface.at("outline").at(1).at("y") == 1.0);
    CHECK_THAT(surface.at("thickness").get<double>(), WithinAbs(0.05, 1e-9));
    CHECK(surface.at("material").is_null());

    const auto lawn = sample.run({"site", "surface", "add", "--points", "0,-6 4,-6 4,-3", "--kind", "lawn",
                                  "--thickness", "0"});
    REQUIRE(lawn.exitCode == kExitOk);
    CHECK(lawn.answer.at("result").at("id") == "ss2");
    CHECK(lawn.answer.at("result").at("kind") == "lawn");
    CHECK(lawn.answer.at("result").at("outline").size() == 3);
    CHECK(lawn.answer.at("result").at("thickness") == 0.0);

    const auto site = savedSite(sample);
    REQUIRE(site.at("surfaces").size() == 2);
    CHECK(site.at("surfaces").at(0).at("id") == "ss1");
    CHECK(site.at("surfaces").at(1).at("kind") == "lawn");
}

TEST_CASE("site surface add refuses bad points and values and changes nothing", "[cli][site]") {
    Sample sample("site-surface-refuse");
    const std::string before = readFile(sample.folder / "plan.json");

    const auto text = sample.run({"site", "surface", "add", "--points", "6,1", "nine,1", "9,3"});
    CHECK(text.exitCode == kExitBadArguments);
    CHECK(errorCode(text) == "bad_arguments");
    const auto two = sample.run({"site", "surface", "add", "--points", "6,1", "9,1"});
    CHECK(two.exitCode == kExitFailed);
    CHECK(errorCode(two) == "invalid_value");
    const auto thick = sample.run({"site", "surface", "add", "--points", "6,1", "9,1", "9,3", "--thickness", "0.6"});
    CHECK(errorCode(thick) == "invalid_value");
    const auto kind = sample.run({"site", "surface", "add", "--points", "6,1", "9,1", "9,3", "--kind", "pond"});
    CHECK(kind.exitCode == kExitBadArguments);
    const auto none = sample.run({"site", "surface", "add"});
    CHECK(none.exitCode == kExitBadArguments);
    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("site surface set changes what is given and site surface remove takes it away", "[cli][site]") {
    Sample sample("site-surface-set");
    REQUIRE(sample.run({"site", "surface", "add", "--points", "6,1", "9,1", "9,3", "6,3"}).exitCode == kExitOk);

    const auto set = sample.run({"site", "surface", "set", "ss1", "--kind", "driveway", "--thickness", "0.1"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("kind") == "driveway");
    CHECK_THAT(set.answer.at("result").at("thickness").get<double>(), WithinAbs(0.1, 1e-9));
    CHECK(set.answer.at("result").at("outline").size() == 4);

    const auto moved = sample.run({"site", "surface", "set", "ss1", "--points", "6,1;8,1;8,2"});
    REQUIRE(moved.exitCode == kExitOk);
    CHECK(moved.answer.at("result").at("outline").size() == 3);
    CHECK(moved.answer.at("result").at("kind") == "driveway");

    const std::string before = readFile(sample.folder / "plan.json");
    CHECK(errorCode(sample.run({"site", "surface", "set", "ss1"})) == "bad_arguments");
    CHECK(errorCode(sample.run({"site", "surface", "set", "ss9", "--kind", "lawn"})) == "not_found");
    CHECK(errorCode(sample.run({"site", "surface", "set", "ss1", "--points", "6,1", "8,1"})) == "invalid_value");
    CHECK(readFile(sample.folder / "plan.json") == before);

    const auto removed = sample.run({"site", "surface", "remove", "ss1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "ss1");
    CHECK(savedSite(sample).at("surfaces").empty());
    CHECK(errorCode(sample.run({"site", "surface", "remove", "ss1"})) == "not_found");
}

TEST_CASE("site fence add draws a fence in a railing style and site wall add a boundary wall", "[cli][site]") {
    Sample sample("site-fence-add");
    const auto fence = sample.run({"site", "fence", "add", "--points", "-4,-4", "9,-4", "9,9", "-4,9", "--closed", "on",
                                   "--style", "spindles", "--height", "1.0"});
    REQUIRE(fence.exitCode == kExitOk);
    CHECK(fence.answer.at("command") == "site fence add");
    const auto& entry = fence.answer.at("result");
    CHECK(entry.at("id") == "sb1");
    CHECK(entry.at("kind") == "fence");
    CHECK(entry.at("points").size() == 4);
    CHECK(entry.at("closed") == true);
    CHECK(entry.at("style") == "spindles");
    CHECK(entry.at("height") == 1.0);
    CHECK_THAT(entry.at("thickness").get<double>(), WithinAbs(0.1, 1e-9));
    CHECK_THAT(entry.at("length").get<double>(), WithinAbs(52.0, 1e-9));
    CHECK(entry.at("gates").empty());
    CHECK(entry.at("material").is_null());

    const auto wall = sample.run({"site", "wall", "add", "--points", "12,-2", "12,6", "--height", "1.8", "--thickness",
                                  "0.2"});
    REQUIRE(wall.exitCode == kExitOk);
    CHECK(wall.answer.at("result").at("id") == "sb2");
    CHECK(wall.answer.at("result").at("kind") == "wall");
    CHECK(wall.answer.at("result").at("style").is_null());
    CHECK(wall.answer.at("result").at("closed") == false);
    CHECK_THAT(wall.answer.at("result").at("length").get<double>(), WithinAbs(8.0, 1e-9));

    const auto site = savedSite(sample);
    REQUIRE(site.at("boundaries").size() == 2);
    CHECK(site.at("boundaries").at(0).at("style") == "spindles");
    CHECK(site.at("boundaries").at(1).at("kind") == "wall");
    CHECK(site.at("boundaries").at(1).at("height") == 1.8);
}

TEST_CASE("site fence add refuses a bad line, style or height and changes nothing", "[cli][site]") {
    Sample sample("site-fence-refuse");
    const std::string before = readFile(sample.folder / "plan.json");
    CHECK(errorCode(sample.run({"site", "fence", "add", "--points", "6,-2"})) == "invalid_value");
    CHECK(errorCode(sample.run({"site", "fence", "add", "--points", "6,-2", "6.05,-2"})) == "invalid_value");
    CHECK(errorCode(sample.run({"site", "fence", "add", "--points", "6,-2", "10,-2", "--style", "lattice"})) ==
          "invalid_value");
    CHECK(errorCode(sample.run({"site", "fence", "add", "--points", "6,-2", "10,-2", "--style", "glass", "--height",
                                "2"})) == "invalid_value");
    CHECK(errorCode(sample.run({"site", "wall", "add", "--points", "6,-2", "10,-2", "--height", "5"})) ==
          "invalid_value");
    CHECK(sample.run({"site", "fence", "add", "--points", "6,-2", "10,-2", "--closed", "maybe"}).exitCode ==
          kExitBadArguments);
    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("site fence set and site wall set change one kind only, and remove takes the gates too", "[cli][site]") {
    Sample sample("site-fence-set");
    addCornerFence(sample);
    REQUIRE(sample.run({"site", "wall", "add", "--points", "12,-2", "12,6"}).exitCode == kExitOk);

    const auto set = sample.run({"site", "fence", "set", "sb1", "--style", "cables", "--height", "1.1"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("style") == "cables");
    CHECK_THAT(set.answer.at("result").at("height").get<double>(), WithinAbs(1.1, 1e-9));
    CHECK(set.answer.at("result").at("points").size() == 3);

    const auto taller = sample.run({"site", "wall", "set", "sb2", "--height", "2.2"});
    REQUIRE(taller.exitCode == kExitOk);
    CHECK_THAT(taller.answer.at("result").at("height").get<double>(), WithinAbs(2.2, 1e-9));

    const std::string before = readFile(sample.folder / "plan.json");
    const auto wrongKind = sample.run({"site", "fence", "set", "sb2", "--height", "1.0"});
    CHECK(errorCode(wrongKind) == "invalid_value");
    CHECK(wrongKind.answer.at("error").at("message").get<std::string>().find("site wall set") != std::string::npos);
    CHECK(errorCode(sample.run({"site", "wall", "remove", "sb1"})) == "invalid_value");
    CHECK(errorCode(sample.run({"site", "fence", "set", "sb9", "--height", "1.0"})) == "not_found");
    CHECK(errorCode(sample.run({"site", "fence", "set", "sb1"})) == "bad_arguments");
    CHECK(readFile(sample.folder / "plan.json") == before);

    REQUIRE(sample.run({"site", "gate", "add", "--boundary", "sb1", "--offset", "2"}).exitCode == kExitOk);
    const auto removed = sample.run({"site", "fence", "remove", "sb1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "sb1");
    CHECK(removed.answer.at("result").at("gates") == nlohmann::json::array({"g1"}));
    const auto site = savedSite(sample);
    REQUIRE(site.at("boundaries").size() == 1);
    CHECK(site.at("boundaries").at(0).at("id") == "sb2");
}

TEST_CASE("site fence set and site wall set turn one kind into the other with --kind and keep line, gates and id",
          "[cli][site]") {
    Sample sample("site-kind");
    addCornerFence(sample);
    REQUIRE(sample.run({"site", "gate", "add", "--boundary", "sb1", "--offset", "2"}).exitCode == kExitOk);

    const auto toWall = sample.run({"site", "fence", "set", "sb1", "--kind", "wall", "--height", "1.8"});
    REQUIRE(toWall.exitCode == kExitOk);
    CHECK(toWall.answer.at("result").at("id") == "sb1");
    CHECK(toWall.answer.at("result").at("kind") == "wall");
    CHECK(toWall.answer.at("result").at("style").is_null());
    CHECK(toWall.answer.at("result").at("points").size() == 3);
    CHECK(toWall.answer.at("result").at("gates").size() == 1);

    const auto back = sample.run({"site", "wall", "set", "sb1", "--kind", "fence"});
    REQUIRE(back.exitCode == kExitOk);
    CHECK(back.answer.at("result").at("kind") == "fence");
    CHECK(back.answer.at("result").at("gates").size() == 1);
    CHECK(back.answer.at("result").at("height").get<double>() <= 1.8);

    const auto styled = sample.run({"site", "wall", "set", "sb1", "--kind", "wall"});
    REQUIRE(styled.exitCode == kExitOk);
    const auto fenced = sample.run({"site", "wall", "set", "sb1", "--kind", "fence", "--style", "cables", "--height", "1.1"});
    REQUIRE(fenced.exitCode == kExitOk);
    CHECK(fenced.answer.at("result").at("style") == "cables");

    const std::string before = readFile(sample.folder / "plan.json");
    CHECK(errorCode(sample.run({"site", "fence", "set", "sb1", "--kind", "wall", "--style", "cables"})) ==
          "bad_arguments");
    CHECK(errorCode(sample.run({"site", "fence", "set", "sb9", "--kind", "wall"})) == "not_found");
    CHECK(sample.run({"site", "fence", "set", "sb1", "--kind", "gate"}).exitCode == kExitBadArguments);
    CHECK(readFile(sample.folder / "plan.json") == before);

    const auto added = sample.run({"site", "fence", "add", "--points", "12,-2", "12,6", "--kind", "wall"});
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("result").at("kind") == "wall");
}

TEST_CASE("site gate add puts swinging and sliding gates on one straight piece of a line", "[cli][site]") {
    Sample sample("site-gate-add");
    addCornerFence(sample);

    const auto swing = sample.run({"site", "gate", "add", "--boundary", "sb1", "--offset", "2", "--width", "1.2"});
    REQUIRE(swing.exitCode == kExitOk);
    CHECK(swing.answer.at("command") == "site gate add");
    const auto& gate = swing.answer.at("result");
    CHECK(gate.at("id") == "g1");
    CHECK(gate.at("boundary") == "sb1");
    CHECK(gate.at("offset") == 2.0);
    CHECK_THAT(gate.at("width").get<double>(), WithinAbs(1.2, 1e-9));
    CHECK(gate.at("kind") == "swing");
    CHECK(gate.at("sliding") == false);

    const auto slide = sample.run({"site", "gate", "add", "--boundary", "sb1", "--offset", "7", "--width", "3",
                                   "--kind", "slide"});
    REQUIRE(slide.exitCode == kExitOk);
    CHECK(slide.answer.at("result").at("id") == "g2");
    CHECK(slide.answer.at("result").at("kind") == "slide");
    CHECK(slide.answer.at("result").at("sliding") == true);

    const auto onWall = sample.run({"site", "wall", "add", "--points", "12,-2", "12,6"});
    REQUIRE(onWall.exitCode == kExitOk);
    const auto wallGate = sample.run({"site", "gate", "add", "--boundary", "sb2", "--offset", "4"});
    REQUIRE(wallGate.exitCode == kExitOk);
    CHECK(wallGate.answer.at("result").at("boundary") == "sb2");
    CHECK_THAT(wallGate.answer.at("result").at("width").get<double>(), WithinAbs(1.0, 1e-9));

    const auto saved = savedSite(sample).at("boundaries").at(0).at("gates");
    REQUIRE(saved.size() == 2);
    CHECK(saved.at(1).at("sliding") == true);
}

TEST_CASE("site gate add refuses a gate over a corner, over another gate or on no boundary", "[cli][site]") {
    Sample sample("site-gate-refuse");
    addCornerFence(sample);
    REQUIRE(sample.run({"site", "gate", "add", "--boundary", "sb1", "--offset", "2"}).exitCode == kExitOk);
    const std::string before = readFile(sample.folder / "plan.json");

    CHECK(errorCode(sample.run({"site", "gate", "add", "--boundary", "sb1", "--offset", "4"})) == "invalid_value");
    CHECK(errorCode(sample.run({"site", "gate", "add", "--boundary", "sb1", "--offset", "2.5"})) == "invalid_value");
    CHECK(errorCode(sample.run({"site", "gate", "add", "--boundary", "sb1", "--offset", "7", "--width", "7"})) ==
          "invalid_value");
    CHECK(errorCode(sample.run({"site", "gate", "add", "--boundary", "sb9", "--offset", "2"})) == "not_found");
    CHECK(sample.run({"site", "gate", "add", "--boundary", "sb1"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"site", "gate", "add", "--boundary", "sb1", "--offset", "7", "--kind", "lift"}).exitCode ==
          kExitBadArguments);
    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("site gate set moves a gate and site gate remove closes the gap", "[cli][site]") {
    Sample sample("site-gate-set");
    addCornerFence(sample);
    REQUIRE(sample.run({"site", "gate", "add", "--boundary", "sb1", "--offset", "2"}).exitCode == kExitOk);

    const auto moved = sample.run({"site", "gate", "set", "g1", "--offset", "7", "--kind", "slide"});
    REQUIRE(moved.exitCode == kExitOk);
    CHECK(moved.answer.at("result").at("id") == "g1");
    CHECK(moved.answer.at("result").at("offset") == 7.0);
    CHECK(moved.answer.at("result").at("sliding") == true);
    CHECK_THAT(moved.answer.at("result").at("width").get<double>(), WithinAbs(1.0, 1e-9));

    const std::string before = readFile(sample.folder / "plan.json");
    CHECK(errorCode(sample.run({"site", "gate", "set", "g1", "--offset", "4"})) == "invalid_value");
    CHECK(errorCode(sample.run({"site", "gate", "set", "g9", "--offset", "2"})) == "not_found");
    CHECK(errorCode(sample.run({"site", "gate", "set", "g1"})) == "bad_arguments");
    CHECK(readFile(sample.folder / "plan.json") == before);

    const auto removed = sample.run({"site", "gate", "remove", "g1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "g1");
    CHECK(removed.answer.at("result").at("boundary") == "sb1");
    CHECK(savedSite(sample).at("boundaries").at(0).at("gates").empty());
    CHECK(errorCode(sample.run({"site", "gate", "remove", "g1"})) == "not_found");
}

TEST_CASE("site ground set turns the ground on and site ground clear turns it off", "[cli][site]") {
    Sample sample("site-ground");
    const auto on = sample.run({"site", "ground", "set"});
    REQUIRE(on.exitCode == kExitOk);
    CHECK(on.answer.at("command") == "site ground set");
    CHECK(on.answer.at("result").at("enabled") == true);
    CHECK(on.answer.at("result").at("margin") == 10.0);
    CHECK(on.answer.at("result").at("material").is_null());

    const auto margin = sample.run({"site", "ground", "set", "--margin", "4"});
    REQUIRE(margin.exitCode == kExitOk);
    CHECK(margin.answer.at("result").at("margin") == 4.0);
    CHECK(savedSite(sample).at("ground").at("enabled") == true);

    const std::string before = readFile(sample.folder / "plan.json");
    CHECK(errorCode(sample.run({"site", "ground", "set", "--margin", "600"})) == "invalid_value");
    CHECK(errorCode(sample.run({"site", "ground", "set", "--margin", "-1"})) == "invalid_value");
    CHECK(readFile(sample.folder / "plan.json") == before);

    const auto off = sample.run({"site", "ground", "clear"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK(off.answer.at("result").at("enabled") == false);
    CHECK(off.answer.at("result").at("margin") == 4.0);
    CHECK(savedSite(sample).at("ground").at("enabled") == false);
}

TEST_CASE("foundation set turns the band on with its sizes and foundation clear turns it off", "[cli][site]") {
    Sample sample("site-foundation");
    const auto on = sample.run({"foundation", "set"});
    REQUIRE(on.exitCode == kExitOk);
    CHECK(on.answer.at("command") == "foundation set");
    CHECK(on.answer.at("result").at("enabled") == true);
    CHECK_THAT(on.answer.at("result").at("height").get<double>(), WithinAbs(0.45, 1e-9));
    CHECK_THAT(on.answer.at("result").at("step_out").get<double>(), WithinAbs(0.03, 1e-9));

    const auto sized = sample.run({"foundation", "set", "--height", "0.6", "--step-out", "0.05"});
    REQUIRE(sized.exitCode == kExitOk);
    CHECK_THAT(sized.answer.at("result").at("height").get<double>(), WithinAbs(0.6, 1e-9));
    CHECK_THAT(sized.answer.at("result").at("step_out").get<double>(), WithinAbs(0.05, 1e-9));
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK(plan.at("foundation").at("enabled") == true);
    CHECK_THAT(plan.at("foundation").at("step_out").get<double>(), WithinAbs(0.05, 1e-9));

    const std::string before = readFile(sample.folder / "plan.json");
    CHECK(errorCode(sample.run({"foundation", "set", "--height", "3"})) == "invalid_value");
    CHECK(errorCode(sample.run({"foundation", "set", "--step-out", "0.4"})) == "invalid_value");
    CHECK(readFile(sample.folder / "plan.json") == before);

    const auto off = sample.run({"foundation", "clear"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK(off.answer.at("result").at("enabled") == false);
    CHECK_THAT(off.answer.at("result").at("height").get<double>(), WithinAbs(0.6, 1e-9));
}

TEST_CASE("site list shows the ground, the foundation, boundaries with gates and surfaces", "[cli][site]") {
    Sample sample("site-list");
    const auto empty = sample.run({"site", "list"});
    REQUIRE(empty.exitCode == kExitOk);
    CHECK(empty.answer.at("result").at("ground").at("enabled") == false);
    CHECK(empty.answer.at("result").at("foundation").at("enabled") == false);
    CHECK(empty.answer.at("result").at("boundaries").empty());
    CHECK(empty.answer.at("result").at("surfaces").empty());

    addCornerFence(sample);
    REQUIRE(sample.run({"site", "gate", "add", "--boundary", "sb1", "--offset", "2"}).exitCode == kExitOk);
    REQUIRE(sample.run({"site", "surface", "add", "--points", "6,1", "9,1", "9,3"}).exitCode == kExitOk);
    REQUIRE(sample.run({"foundation", "set"}).exitCode == kExitOk);
    const auto listed = sample.run({"site", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    const auto& result = listed.answer.at("result");
    CHECK(result.at("foundation").at("enabled") == true);
    REQUIRE(result.at("boundaries").size() == 1);
    CHECK(result.at("boundaries").at(0).at("gates").at(0).at("id") == "g1");
    REQUIRE(result.at("surfaces").size() == 1);
    CHECK(result.at("surfaces").at(0).at("id") == "ss1");
}

TEST_CASE("site and foundation commands take catalog materials and none", "[cli][site]") {
    MaterialLibrary library("site-material");
    Sample sample("site-material-project");
    const auto path = sample.run({"site", "surface", "add", "--points", "6,1", "9,1", "9,3", "--material", "grey_tile"});
    REQUIRE(path.exitCode == kExitOk);
    CHECK(path.answer.at("result").at("material") == "grey_tile");
    const auto wall = sample.run({"site", "wall", "add", "--points", "12,-2", "12,6", "--material", "red_brick"});
    REQUIRE(wall.exitCode == kExitOk);
    CHECK(wall.answer.at("result").at("material") == "red_brick");
    const auto gate = sample.run({"site", "gate", "add", "--boundary", "sb1", "--offset", "4", "--material",
                                  "painted_wood"});
    REQUIRE(gate.exitCode == kExitOk);
    CHECK(gate.answer.at("result").at("material") == "painted_wood");
    const auto ground = sample.run({"site", "ground", "set", "--material", "stone_wall"});
    REQUIRE(ground.exitCode == kExitOk);
    CHECK(ground.answer.at("result").at("material") == "stone_wall");
    const auto band = sample.run({"foundation", "set", "--material", "stone_wall"});
    REQUIRE(band.exitCode == kExitOk);
    CHECK(band.answer.at("result").at("material") == "stone_wall");

    const auto cleared = sample.run({"site", "surface", "set", "ss1", "--material", "none"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK(cleared.answer.at("result").at("material").is_null());

    const std::string before = readFile(sample.folder / "plan.json");
    CHECK(errorCode(sample.run({"site", "wall", "set", "sb1", "--material", "nothing_here"})) == "not_found");
    CHECK(errorCode(sample.run({"foundation", "set", "--material", "nothing_here"})) == "not_found");
    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("site edits follow the lock rules and site list never is refused", "[cli][site]") {
    Sample sample("site-lock");
    addCornerFence(sample);
    appOpens(sample.folder);
    const std::string before = readFile(sample.folder / "plan.json");

    for (const auto& args : std::vector<std::vector<std::string>>{
             {"site", "fence", "set", "sb1", "--height", "1.0"},
             {"site", "gate", "add", "--boundary", "sb1", "--offset", "2"},
             {"site", "surface", "add", "--points", "6,1", "9,1", "9,3"},
             {"site", "ground", "set"},
             {"foundation", "set"},
             {"site", "fence", "remove", "sb1"}}) {
        const auto refused = sample.run(args);
        CHECK(refused.exitCode == kExitFailed);
        CHECK(errorCode(refused) == "locked");
    }
    CHECK(readFile(sample.folder / "plan.json") == before);
    CHECK(sample.run({"site", "list"}).exitCode == kExitOk);

    REQUIRE(sample.run({"session", "begin"}).exitCode == kExitOk);
    CHECK(sample.run({"foundation", "set"}).exitCode == kExitOk);
    REQUIRE(sample.run({"session", "end"}).exitCode == kExitOk);
}

TEST_CASE("build --check lists the site problems", "[cli][site][build]") {
    Sample sample("site-check");
    sample.drawRoomSquare();
    addCornerFence(sample);
    REQUIRE(sample.run({"site", "fence", "add", "--points", "0,5", "6,5"}).exitCode == kExitOk);
    REQUIRE(sample.run({"site", "surface", "add", "--points", "7,0", "10,0", "10,2", "8,-1"}).exitCode == kExitOk);

    // A style that is not installed and a gate over the corner can only come from a file written elsewhere.
    auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    auto& fence = plan.at("site").at("boundaries").at(0);
    fence["style"] = "not_installed";
    fence["gates"] = nlohmann::json::array(
        {{{"id", "g9"}, {"offset", 4.0}, {"width", 1.0}, {"sliding", false}, {"material", nullptr}}});
    {
        std::ofstream out(sample.folder / "plan.json", std::ios::binary);
        out << plan.dump(2);
    }

    const auto checked = sample.run({"build", "--check"});
    REQUIRE(checked.exitCode == kExitOk);
    std::set<std::pair<std::string, std::string>> found;
    for (const auto& problem : checked.answer.at("result").at("problems")) {
        const auto& object = problem.at("object");
        found.insert({problem.at("code").get<std::string>(), object.is_string() ? object.get<std::string>() : ""});
    }
    CHECK(found.count({"site_outline_invalid", "ss1"}) == 1);
    CHECK(found.count({"gate_off_boundary", "g9"}) == 1);
    CHECK(found.count({"railing_style_unknown", "sb1"}) == 1);
    CHECK(found.count({"site_overlaps_building", "sb2"}) == 1);
    CHECK(checked.answer.at("result").at("error_count").get<int>() >= 2);
}

TEST_CASE("help lists the site and foundation commands", "[cli][site]") {
    const auto outcome = runChecked({"help"});
    std::vector<std::string> names;
    for (const auto& command : outcome.answer.at("result").at("commands")) {
        names.push_back(command.at("command").get<std::string>());
    }
    for (const char* wanted :
         {"site list", "site ground set", "site ground clear", "site surface add", "site surface set",
          "site surface remove", "site fence add", "site fence set", "site fence remove", "site wall add",
          "site wall set", "site wall remove", "site gate add", "site gate set", "site gate remove", "foundation set",
          "foundation clear"}) {
        INFO(wanted);
        CHECK(std::ranges::find(names, wanted) != names.end());
    }
    CHECK(plynth::cli::isCommandWord("site"));
    CHECK(plynth::cli::isCommandWord("foundation"));
}

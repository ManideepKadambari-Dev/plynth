#include "SampleProject.h"

#include <plynth/cli/Cli.h>
#include "SettingsGuard.h"

#include <plynth/core/IesProfiles.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::readFile;
using plynth::cli::testing::runChecked;
using plynth::cli::testing::Sample;

TEST_CASE("light plan lights a living room with a grid of downlights and replaces them when run again", "[cli][lightplan]") {
    plynth::cli::testing::GuardedSettingsReset reset;
    Sample sample("light-plan");
    sample.drawRoomSquare();
    const auto planned = sample.run({"light", "plan", "--room", "r1"});
    REQUIRE(planned.exitCode == kExitOk);
    CHECK(planned.answer.at("command") == "light plan");
    const auto& result = planned.answer.at("result");
    CHECK(result.at("library") == false);
    CHECK(result.at("placed") == 9);
    CHECK(result.at("replaced") == 0);
    REQUIRE(result.at("rooms").size() == 1);
    const auto& room = result.at("rooms").at(0);
    CHECK(room.at("room") == "r1");
    CHECK(room.at("rule") == "living");
    REQUIRE(room.at("lights").size() == 9);
    for (const auto& light : room.at("lights")) {
        CHECK(light.at("fixture") == "downlight");
        CHECK(light.at("role") == "main");
        CHECK(light.at("kelvin") == 2700.0);
        CHECK(light.at("ies") == "downlight_wide");
        CHECK(light.at("planned") == true);
        CHECK(light.at("scenes").at("evening") == 0.6);
    }

    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK(plan.at("version") == 19);
    const auto& saved = plan.at("floors").at(0).at("lights");
    REQUIRE(saved.size() == 9);
    CHECK(saved.at(0).at("fixture") == "downlight");
    CHECK(saved.at(0).at("planned") == true);

    const auto again = sample.run({"light", "plan", "--room", "r1"});
    REQUIRE(again.exitCode == kExitOk);
    CHECK(again.answer.at("result").at("replaced") == 9);
    CHECK(nlohmann::json::parse(readFile(sample.folder / "plan.json")).at("floors").at(0).at("lights").size() == 9);

    const auto listed = sample.run({"light", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("result").at("lights").at(0).at("fixture") == "downlight");
    CHECK(listed.answer.at("result").at("lights").at(0).at("planned") == true);
}

TEST_CASE("light plan of the building also lights the outside of the ground floor unless told not to", "[cli][lightplan]") {
    plynth::cli::testing::GuardedSettingsReset reset;
    Sample sample("light-plan-building");
    sample.drawRoomSquare();
    const auto planned = sample.run({"light", "plan"});
    REQUIRE(planned.exitCode == kExitOk);
    const auto& rooms = planned.answer.at("result").at("rooms");
    REQUIRE(rooms.size() == 2);
    CHECK(rooms.at(1).at("room").is_null());
    CHECK(rooms.at(1).at("rule") == "outside");
    CHECK_FALSE(rooms.at(1).at("lights").empty());

    const auto cleared = sample.run({"light", "clear"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK(cleared.answer.at("result").at("removed") == planned.answer.at("result").at("placed"));

    const auto inside = sample.run({"light", "plan", "--no-outside"});
    REQUIRE(inside.exitCode == kExitOk);
    CHECK(inside.answer.at("result").at("rooms").size() == 1);

    const auto both = sample.run({"light", "plan", "--room", "r1", "--floor", "f1"});
    CHECK(both.exitCode == kExitBadArguments);
    const auto unknown = sample.run({"light", "plan", "--room", "r404"});
    REQUIRE(unknown.exitCode == kExitFailed);
    CHECK(errorCode(unknown) == "not_found");
}

TEST_CASE("light clear removes only planned lights and says when there are none", "[cli][lightplan]") {
    plynth::cli::testing::GuardedSettingsReset reset;
    Sample sample("light-clear");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"light", "add", "--x", "2", "--y", "4"}).exitCode == kExitOk);
    REQUIRE(sample.run({"light", "plan", "--room", "r1"}).exitCode == kExitOk);
    const auto cleared = sample.run({"light", "clear", "--room", "r1"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK(cleared.answer.at("result").at("removed") == 9);
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    REQUIRE(plan.at("floors").at(0).at("lights").size() == 1);
    CHECK_FALSE(plan.at("floors").at(0).at("lights").at(0).contains("planned"));
    const auto none = sample.run({"light", "clear", "--room", "r1"});
    REQUIRE(none.exitCode == kExitFailed);
    CHECK(errorCode(none) == "not_found");
}

TEST_CASE("light scene picks the scene the build uses and none clears it", "[cli][lightplan]") {
    Sample sample("light-scene");
    const auto evening = sample.run({"light", "scene", "evening"});
    REQUIRE(evening.exitCode == kExitOk);
    CHECK(evening.answer.at("result").at("scene") == "evening");
    CHECK(nlohmann::json::parse(readFile(sample.folder / "plan.json")).at("light_scene") == "evening");
    const auto none = sample.run({"light", "scene", "none"});
    REQUIRE(none.exitCode == kExitOk);
    CHECK(none.answer.at("result").at("scene").is_null());
    CHECK_FALSE(nlohmann::json::parse(readFile(sample.folder / "plan.json")).contains("light_scene"));
    CHECK(sample.run({"light", "scene", "dusk"}).exitCode == kExitBadArguments);
}

TEST_CASE("light look changes a light's fixture, colour temperature, profile and scene levels", "[cli][lightplan]") {
    plynth::cli::testing::GuardedSettingsReset reset;
    Sample sample("light-look");
    sample.drawRoomSquare();
    const auto added = sample.run({"light", "add", "--x", "2", "--y", "4"});
    REQUIRE(added.exitCode == kExitOk);
    const std::string id = added.answer.at("result").at("id");
    const auto looked = sample.run({"light", "look", id, "--fixture", "pendant", "--role", "task", "--kelvin", "2200", "--lumens",
                                    "650", "--ies", "pendant", "--ies-brightness", "on", "--scene", "night=0.5", "--scene", "day=0"});
    REQUIRE(looked.exitCode == kExitOk);
    const auto& light = looked.answer.at("result");
    CHECK(light.at("fixture") == "pendant");
    CHECK(light.at("role") == "task");
    CHECK(light.at("kelvin") == 2200.0);
    CHECK(light.at("lumens") == 650.0);
    CHECK(light.at("ies") == "pendant");
    CHECK(light.at("ies_brightness") == true);
    CHECK(light.at("scenes").at("night") == 0.5);
    CHECK(light.at("scenes").at("day") == 0.0);

    const auto reset2 = sample.run({"light", "look", id, "--kelvin", "default", "--ies", "none", "--fixture", "none"});
    REQUIRE(reset2.exitCode == kExitOk);
    CHECK(reset2.answer.at("result").at("kelvin").is_null());
    CHECK(reset2.answer.at("result").at("ies").is_null());
    CHECK(reset2.answer.at("result").at("fixture").is_null());

    CHECK(sample.run({"light", "look", id}).exitCode == kExitBadArguments);
    const auto badKelvin = sample.run({"light", "look", id, "--kelvin", "500"});
    REQUIRE(badKelvin.exitCode == kExitFailed);
    CHECK(errorCode(badKelvin) == "invalid_value");
    const auto badFixture = sample.run({"light", "look", id, "--fixture", "chandelier_9000"});
    REQUIRE(badFixture.exitCode == kExitFailed);
    CHECK(errorCode(badFixture) == "invalid_value");
    const auto badScene = sample.run({"light", "look", id, "--scene", "night"});
    REQUIRE(badScene.exitCode == kExitFailed);
    CHECK(errorCode(badScene) == "invalid_value");
}

TEST_CASE("light fixtures and light rules list the registries without a project", "[cli][lightplan]") {
    const auto fixtures = runChecked({"light", "fixtures"});
    REQUIRE(fixtures.exitCode == kExitOk);
    bool pendant = false;
    for (const auto& f : fixtures.answer.at("result").at("fixtures")) {
        if (f.at("id") == "pendant") {
            pendant = true;
            CHECK(f.at("mount") == "hanging");
            CHECK(f.at("role") == "task");
            CHECK(f.at("ies") == "pendant");
        }
    }
    CHECK(pendant);
    const auto rules = runChecked({"light", "rules"});
    REQUIRE(rules.exitCode == kExitOk);
    bool kitchen = false;
    for (const auto& r : rules.answer.at("result").at("rules")) {
        if (r.at("id") == "kitchen") {
            kitchen = true;
            CHECK(r.at("lux") == 300.0);
            CHECK(r.at("kelvin") == 3000.0);
        }
    }
    CHECK(kitchen);
    CHECK(rules.answer.at("result").at("scenes") == nlohmann::json::array({"day", "evening", "night"}));
}

TEST_CASE("ies list shows Plynth's own profiles, and ies import and remove manage the library's", "[cli][ies]") {
    plynth::cli::testing::GuardedSettingsReset reset;
    const auto own = runChecked({"ies", "list"});
    REQUIRE(own.exitCode == kExitOk);
    REQUIRE(own.answer.at("result").at("profiles").size() == 5);
    CHECK(own.answer.at("result").at("profiles").at(0).at("name") == "downlight_narrow");
    CHECK(own.answer.at("result").at("profiles").at(0).at("built_in") == true);

    const Sample sample("ies-import");
    const auto library = sample.temp.path() / "Library";
    REQUIRE(runChecked({"library", "init", plynth::cli::testing::utf8(library), "--use"}).exitCode == kExitOk);
    const auto file = sample.temp.path() / "Cove Wash.ies";
    std::ofstream(file, std::ios::binary) << *plynth::builtInIesText("wall_washer");
    const auto imported = runChecked({"ies", "import", plynth::cli::testing::utf8(file)});
    REQUIRE(imported.exitCode == kExitOk);
    CHECK(imported.answer.at("result").at("name") == "cove_wash");
    CHECK(imported.answer.at("result").at("built_in") == false);
    CHECK(std::filesystem::exists(library / "ies" / "cove_wash.ies"));
    const auto twice = runChecked({"ies", "import", plynth::cli::testing::utf8(file)});
    REQUIRE(twice.exitCode == kExitFailed);
    CHECK(errorCode(twice) == "already_exists");
    REQUIRE(runChecked({"ies", "import", plynth::cli::testing::utf8(file), "--replace"}).exitCode == kExitOk);
    CHECK(runChecked({"ies", "list"}).answer.at("result").at("profiles").size() == 6);

    const auto bad = sample.temp.path() / "broken.ies";
    std::ofstream(bad, std::ios::binary) << "not a profile";
    const auto refused = runChecked({"ies", "import", plynth::cli::testing::utf8(bad)});
    REQUIRE(refused.exitCode == kExitFailed);
    CHECK(errorCode(refused) == "invalid_value");

    const auto removed = runChecked({"ies", "remove", "cove_wash"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "cove_wash");
    const auto ownStays = runChecked({"ies", "remove", "pendant"});
    REQUIRE(ownStays.exitCode == kExitFailed);
    CHECK(errorCode(ownStays) == "invalid_value");
}

TEST_CASE("the agent guides name the light plan and IES import", "[cli][agent][lightplan]") {
    const std::filesystem::path docs(PLYNTH_DOCS_DIR);
    for (const std::filesystem::path& file : {docs / "templates" / "SKILL.md", docs / "templates" / "project-agents.md", docs / "AI_INTEGRATION.md"}) {
        INFO(file.string());
        const std::string text = readFile(file);
        CHECK(text.find("plynth light plan") != std::string::npos);
        CHECK(text.find("plynth ies import") != std::string::npos);
    }
}

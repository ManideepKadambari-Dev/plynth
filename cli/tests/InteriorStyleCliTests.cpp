#include "FakeBlender.h"
#include "SampleProject.h"
#include "SettingsGuard.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::readFile;
using plynth::cli::testing::runChecked;
using plynth::cli::testing::Sample;
using plynth::cli::testing::utf8;

namespace {

// Resets the settings and points the sample folders at the source tree, since Release builds do not find it
// by themselves.
struct SettingsReset {
    plynth::cli::testing::GuardedSettingsReset settings;
    plynth::cli::testing::ScopedEnvironment samples{"PLYNTH_SAMPLES", PLYNTH_SAMPLES_DIR};
};

// The text of a project file as JSON.
nlohmann::json readJson(const Sample& sample, const char* name) {
    return nlohmann::json::parse(readFile(sample.folder / name));
}

// The id of the one room the sample square holds.
std::string roomId(const Sample& sample) {
    return readJson(sample, "plan.json").at("floors").at(0).at("rooms").at(0).at("id").get<std::string>();
}

}

TEST_CASE("interior styles lists the sample styles without a project or a library", "[cli][interiorstyle]") {
    SettingsReset reset;
    const plynth::cli::testing::TempFolder temp("interior-styles");
    const auto outcome = runChecked({"interior", "styles"}, temp.path());
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(outcome.answer.at("command") == "interior styles");
    const auto& styles = outcome.answer.at("result").at("styles");
    REQUIRE(styles.size() == 8);
    std::vector<std::string> ids;
    for (const auto& style : styles) {
        ids.push_back(style.at("id").get<std::string>());
        CHECK(style.at("sample") == true);
        CHECK_FALSE(style.at("name").get<std::string>().empty());
    }
    CHECK(ids == std::vector<std::string>{"classic", "industrial", "luxury", "modern_minimal", "plain", "poor", "scandinavian", "shack"});
    CHECK(outcome.answer.at("result").at("refused").empty());
}

TEST_CASE("interior show gives one style and refuses an unknown one", "[cli][interiorstyle]") {
    SettingsReset reset;
    const plynth::cli::testing::TempFolder temp("interior-show");
    const auto shown = runChecked({"interior", "show", "luxury"}, temp.path());
    REQUIRE(shown.exitCode == kExitOk);
    const auto& style = shown.answer.at("result");
    CHECK(style.at("id") == "luxury");
    CHECK(style.at("materials").at("floor") == "grey_tile");
    CHECK(style.at("false_ceiling").at("style") == "cove");
    CHECK(style.at("fixtures").at(0).at("kind") == "downlight");
    CHECK_FALSE(style.contains("format"));

    const auto missing = runChecked({"interior", "show", "palace"}, temp.path());
    CHECK(missing.exitCode == kExitFailed);
    CHECK(errorCode(missing) == "not_found");
}

TEST_CASE("interior apply styles one room or the whole building and saves it", "[cli][interiorstyle]") {
    SettingsReset reset;
    const Sample sample("interior-apply");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"opening", "add", "--wall", "w1", "--offset", "2", "--type", "window"}).exitCode == kExitOk);
    const std::string room = roomId(sample);

    const auto one = sample.run({"interior", "apply", "luxury", "--room", room});
    REQUIRE(one.exitCode == kExitOk);
    CHECK(one.answer.at("command") == "interior apply");
    const auto& result = one.answer.at("result");
    CHECK(result.at("style") == "luxury");
    CHECK(result.at("room") == room);
    CHECK(result.at("building") == false);
    CHECK(result.at("rooms").size() == 1);
    CHECK(result.at("fixture_sets") == 1);
    auto plan = readJson(sample, "plan.json");
    const auto& r = plan.at("floors").at(0).at("rooms").at(0);
    CHECK(r.at("interior_style") == "luxury");
    CHECK(r.at("floor_material") == "grey_tile");
    CHECK(r.at("false_ceiling").at("style") == "cove");
    CHECK(plan.at("floors").at(0).at("ceiling_fixtures").size() == 1);
    CHECK_FALSE(plan.contains("interior_style"));

    const auto shack = sample.run({"interior", "apply", "shack"});
    REQUIRE(shack.exitCode == kExitOk);
    CHECK(shack.answer.at("result").at("building") == true);
    CHECK(shack.answer.at("result").at("room").is_null());
    plan = readJson(sample, "plan.json");
    CHECK(plan.at("interior_style") == "shack");
    CHECK_THAT(plan.at("ruin").at("amount").get<double>(), WithinAbs(0.2, 1e-9));
    CHECK_FALSE(plan.at("floors").at(0).at("rooms").at(0).contains("false_ceiling"));
    const auto project = readJson(sample, "project.json");
    CHECK_THAT(project.at("look").at("weathering").at("amount").get<double>(), WithinAbs(0.9, 1e-9));
}

TEST_CASE("interior apply refuses an unknown style or room and leaves the project untouched", "[cli][interiorstyle]") {
    SettingsReset reset;
    const Sample sample("interior-apply-refused");
    sample.drawRoomSquare();
    const std::string before = readFile(sample.folder / "project.json") + readFile(sample.folder / "plan.json");
    const auto missing = sample.run({"interior", "apply", "palace"});
    CHECK(missing.exitCode == kExitFailed);
    CHECK(errorCode(missing) == "not_found");
    const auto noRoom = sample.run({"interior", "apply", "plain", "--room", "ghost"});
    CHECK(noRoom.exitCode == kExitFailed);
    CHECK(errorCode(noRoom) == "not_found");
    CHECK(sample.run({"interior", "apply"}).exitCode == kExitBadArguments);
    CHECK(before == readFile(sample.folder / "project.json") + readFile(sample.folder / "plan.json"));
}

TEST_CASE("interior save keeps a room's look in the library and interior apply uses it", "[cli][interiorstyle]") {
    SettingsReset reset;
    const Sample sample("interior-save");
    sample.drawRoomSquare();
    const auto library = sample.temp.path() / "Library";
    REQUIRE(runChecked({"library", "init", utf8(library), "--use"}).exitCode == kExitOk);
    const std::string room = roomId(sample);
    REQUIRE(sample.run({"interior", "apply", "poor", "--room", room}).exitCode == kExitOk);

    const auto saved = sample.run({"interior", "save", "my_room", "--room", room, "--name", "My room"});
    REQUIRE(saved.exitCode == kExitOk);
    const auto& result = saved.answer.at("result");
    CHECK(result.at("id") == "my_room");
    CHECK(result.at("name") == "My room");
    CHECK(result.at("sample") == false);
    CHECK(result.at("materials").at("floor") == "concrete");
    CHECK(std::filesystem::is_regular_file(library / "styles" / "interiors" / "my_room.interior.json"));

    const auto list = runChecked({"interior", "styles"}, sample.temp.path());
    REQUIRE(list.exitCode == kExitOk);
    CHECK(list.answer.at("result").at("styles").size() == 9);

    CHECK(errorCode(sample.run({"interior", "save", "my_room", "--room", room})) == "already_exists");
    CHECK(errorCode(sample.run({"interior", "save", "luxury"})) == "already_exists");
    CHECK(errorCode(sample.run({"interior", "save", "other", "--room", "ghost"})) == "not_found");

    REQUIRE(sample.run({"interior", "apply", "plain"}).exitCode == kExitOk);
    const auto mine = sample.run({"interior", "apply", "my_room", "--room", room});
    REQUIRE(mine.exitCode == kExitOk);
    CHECK(readJson(sample, "plan.json").at("floors").at(0).at("rooms").at(0).at("interior_style") == "my_room");
}

TEST_CASE("interior show gives the light and the room types of a version 2 style", "[cli][interiorstyle][issue300]") {
    SettingsReset reset;
    const plynth::cli::testing::TempFolder temp("interior-show-rooms");
    const auto shown = runChecked({"interior", "show", "classic"}, temp.path());
    REQUIRE(shown.exitCode == kExitOk);
    const auto& style = shown.answer.at("result");
    CHECK(style.at("light").at("kelvin") == 2700.0);
    CHECK(style.at("light").at("swaps").at("downlight") == "ceiling_light");
    CHECK(style.at("rooms").at("bathroom").at("materials").at("floor") == "grey_tile");
    CHECK(style.at("rooms").at("bathroom").at("details").at("cornice") == false);
    CHECK(style.at("rooms").at("office").at("light").at("kelvin") == 4000.0);
}

TEST_CASE("interior apply keeps values set by hand, takes a floor and reports what it kept", "[cli][interiorstyle][issue300]") {
    SettingsReset reset;
    const Sample sample("interior-apply-keep");
    sample.drawRoomSquare();
    const std::string room = roomId(sample);
    REQUIRE(sample.run({"interior", "apply", "plain", "--room", room}).exitCode == kExitOk);
    auto plan = readJson(sample, "plan.json");
    plan["floors"][0]["rooms"][0]["wall_material"] = "painted_wood";
    {
        std::ofstream out(sample.folder / "plan.json", std::ios::binary | std::ios::trunc);
        out << plan.dump(2) << "\n";
    }
    const std::string floor = plan.at("floors").at(0).at("id").get<std::string>();

    const auto kept = sample.run({"interior", "apply", "classic", "--floor", floor});
    REQUIRE(kept.exitCode == kExitOk);
    const auto& result = kept.answer.at("result");
    CHECK(result.at("floor") == floor);
    CHECK(result.at("room").is_null());
    CHECK(result.at("building") == false);
    CHECK(result.at("rooms") == nlohmann::json::array({room}));
    REQUIRE(result.at("kept").size() == 1);
    CHECK(result.at("kept").at(0).at("id") == room);
    CHECK(result.at("kept").at(0).at("what") == "wall_material");
    CHECK(result.at("lights_changed") == 0);
    CHECK(result.at("furnished").empty());
    CHECK(result.at("items_placed") == 0);
    plan = readJson(sample, "plan.json");
    const auto& r = plan.at("floors").at(0).at("rooms").at(0);
    CHECK(r.at("wall_material") == "painted_wood");
    CHECK(r.at("floor_material") == "oak_planks");
    CHECK(r.at("interior_style") == "classic");
    CHECK_FALSE(plan.contains("interior_style"));

    const auto replaced = sample.run({"interior", "apply", "classic", "--room", room, "--replace-hand-set"});
    REQUIRE(replaced.exitCode == kExitOk);
    CHECK(replaced.answer.at("result").at("kept").empty());
    CHECK(readJson(sample, "plan.json").at("floors").at(0).at("rooms").at(0).at("wall_material") == "light_render");

    const auto noFloor = sample.run({"interior", "apply", "classic", "--floor", "f_ghost"});
    CHECK(noFloor.exitCode == kExitFailed);
    CHECK(errorCode(noFloor) == "not_found");
}

TEST_CASE("interior apply --furnish needs a library and places nothing from an empty one", "[cli][interiorstyle][issue300]") {
    SettingsReset reset;
    const Sample sample("interior-apply-furnish");
    sample.drawRoomSquare();
    const std::string room = roomId(sample);
    const auto library = sample.temp.path() / "Library";
    REQUIRE(runChecked({"library", "init", utf8(library), "--use"}).exitCode == kExitOk);
    const auto furnished = sample.run({"interior", "apply", "scandinavian", "--room", room, "--furnish"});
    REQUIRE(furnished.exitCode == kExitOk);
    CHECK(furnished.answer.at("result").at("items_placed") == 0);
    CHECK(furnished.answer.at("result").at("furnished").empty());
    CHECK(readJson(sample, "plan.json").at("floors").at(0).at("rooms").at(0).at("interior_style") == "scandinavian");
}

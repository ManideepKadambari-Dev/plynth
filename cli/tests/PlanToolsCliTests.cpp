#include "FakeBlender.h"
#include "SampleProject.h"
#include "SettingsGuard.h"

#include <plynth/core/EditSession.h>
#include <plynth/core/Library.h>
#include <plynth/core/Settings.h>
#include <plynth/core/catalog/AssetCatalog.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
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

// Writes one asset folder by hand and indexes it.
void makeAsset(const std::filesystem::path& library, const std::string& id, const std::string& category,
               plynth::AssetSize size) {
    plynth::Status status;
    auto catalog = plynth::AssetCatalog::open(plynth::libraryPaths(library), status);
    REQUIRE(status.ok());
    const auto folder = catalog->paths().assetItems / id;
    std::filesystem::create_directories(folder);
    std::ofstream(folder / "asset.blend", std::ios::binary) << "x";
    plynth::AssetInfo info;
    info.id = id;
    info.name = id;
    info.categories = {category};
    info.source.kind = "local_file";
    info.source.reference = id + ".obj";
    info.source.importedAt = plynth::sessionNow();
    info.size = size;
    info.triangles = 12;
    info.blendBytes = 1;
    info.blenderVersion = "5.2.0";
    REQUIRE(plynth::writeAssetInfo(folder / "info.json", info).ok());
    REQUIRE(catalog->indexAsset(info).ok());
}

// A library made by the CLI and set in the settings, with a television, a sofa and a table.
std::filesystem::path makeLibrary(const Sample& sample) {
    const auto library = sample.temp.path() / "Library";
    REQUIRE(runChecked({"library", "init", utf8(library), "--use"}).exitCode == kExitOk);
    makeAsset(library, "tv_a", "tv", {1.23, 0.06, 0.71});
    makeAsset(library, "sofa_a", "sofa", {2.0, 0.9, 0.85});
    makeAsset(library, "table_a", "table", {1.2, 0.8, 0.75});
    makeAsset(library, "door_b", "door", {0.9, 0.1, 2.1});
    return library;
}

// The text of a project file as JSON.
nlohmann::json readJson(const Sample& sample, const char* name) {
    return nlohmann::json::parse(readFile(sample.folder / name));
}

// The room square with a window on the top wall w1 (north), a window on the bottom wall w3 (south) and a door on
// the right wall w2 (east). With north 0 the top of the plan image faces north.
void addOpenings(const Sample& sample) {
    REQUIRE(sample.run({"opening", "add", "--wall", "w1", "--offset", "2", "--type", "window"}).exitCode == kExitOk);
    REQUIRE(sample.run({"opening", "add", "--wall", "w3", "--offset", "2", "--type", "window"}).exitCode == kExitOk);
    REQUIRE(sample.run({"opening", "add", "--wall", "w2", "--offset", "2", "--type", "door"}).exitCode == kExitOk);
}

// The ids of the parts in a select answer.
std::vector<std::string> partIds(const plynth::cli::testing::Outcome& outcome) {
    std::vector<std::string> out;
    for (const auto& part : outcome.answer.at("result").at("parts")) {
        out.push_back(part.at("id").get<std::string>());
    }
    return out;
}

}

TEST_CASE("style list shows the sample styles without a project or a library", "[cli][style]") {
    SettingsReset reset;
    const plynth::cli::testing::TempFolder temp("style-list");
    const auto outcome = runChecked({"style", "list"}, temp.path());
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(outcome.answer.at("command") == "style list");
    const auto& styles = outcome.answer.at("result").at("styles");
    REQUIRE(styles.size() == 3);
    std::vector<std::string> ids;
    for (const auto& style : styles) {
        ids.push_back(style.at("id").get<std::string>());
        CHECK(style.at("sample") == true);
        CHECK(style.at("usable") == true);
        CHECK(style.at("problem").is_null());
        CHECK_FALSE(style.at("name").get<std::string>().empty());
    }
    CHECK(ids == std::vector<std::string>{"cottage", "industrial", "modern"});
    CHECK(outcome.answer.at("result").at("refused").empty());
}

TEST_CASE("style show gives one style and refuses an unknown one", "[cli][style]") {
    SettingsReset reset;
    const plynth::cli::testing::TempFolder temp("style-show");
    const auto shown = runChecked({"style", "show", "modern"}, temp.path());
    REQUIRE(shown.exitCode == kExitOk);
    const auto& style = shown.answer.at("result");
    CHECK(style.at("id") == "modern");
    CHECK(style.at("materials").at("wall_outside") == "light_render");
    CHECK(style.at("roof").at("type") == "flat");
    CHECK(style.at("railing").at("style") == "glass");
    CHECK(style.at("trim").at("skirting").at("profile") == "shadow_gap_base");

    const auto missing = runChecked({"style", "show", "gothic"}, temp.path());
    CHECK(missing.exitCode == kExitFailed);
    CHECK(errorCode(missing) == "not_found");
}

TEST_CASE("style apply changes the whole project at once and saves it", "[cli][style]") {
    SettingsReset reset;
    const Sample sample("style-apply");
    sample.drawRoomSquare();
    addOpenings(sample);
    const auto applied = sample.run({"style", "apply", "cottage"});
    REQUIRE(applied.exitCode == kExitOk);
    CHECK(applied.answer.at("command") == "style apply");
    const auto& result = applied.answer.at("result");
    CHECK(result.at("style") == "cottage");
    CHECK(result.at("cleared_overrides") == true);
    CHECK(result.at("roof_type") == "gable");
    CHECK(result.at("railing_style") == "spindles");
    CHECK(result.at("windows_changed") == 2);

    const auto project = readJson(sample, "project.json");
    CHECK(project.at("materials").at("wall_outside") == "red_brick");
    CHECK(project.at("materials").at("floor") == "oak_planks");
    CHECK(project.at("trim").at("skirting").at("profile") == "classic");
    const auto plan = readJson(sample, "plan.json");
    CHECK(plan.at("roof").at("type") == "gable");
    CHECK_THAT(plan.at("roof").at("pitch").get<double>(), WithinAbs(40.0, 1e-9));

    const auto modern = sample.run({"style", "apply", "modern", "--keep-overrides"});
    REQUIRE(modern.exitCode == kExitOk);
    CHECK(modern.answer.at("result").at("cleared_overrides") == false);
    CHECK(readJson(sample, "project.json").at("materials").at("wall_outside") == "light_render");
    CHECK(readJson(sample, "plan.json").at("roof").at("type") == "flat");
}

TEST_CASE("style apply refuses an unknown style and leaves the project untouched", "[cli][style]") {
    SettingsReset reset;
    const Sample sample("style-apply-refused");
    sample.drawRoomSquare();
    const std::string before = readFile(sample.folder / "project.json") + readFile(sample.folder / "plan.json");
    const auto missing = sample.run({"style", "apply", "gothic"});
    CHECK(missing.exitCode == kExitFailed);
    CHECK(errorCode(missing) == "not_found");
    CHECK(sample.run({"style", "apply"}).exitCode == kExitBadArguments);
    CHECK(before == readFile(sample.folder / "project.json") + readFile(sample.folder / "plan.json"));
}

TEST_CASE("style save keeps the look of a project in the library and style apply uses it", "[cli][style]") {
    SettingsReset reset;
    const Sample sample("style-save");
    sample.drawRoomSquare();
    const auto library = makeLibrary(sample);
    REQUIRE(sample.run({"style", "apply", "industrial"}).exitCode == kExitOk);

    const auto saved = sample.run({"style", "save", "my_look", "--name", "My look", "--description", "From my project."});
    REQUIRE(saved.exitCode == kExitOk);
    const auto& result = saved.answer.at("result");
    CHECK(result.at("id") == "my_look");
    CHECK(result.at("name") == "My look");
    CHECK(result.at("sample") == false);
    CHECK(result.at("roof").at("type") == "sawtooth");
    CHECK(std::filesystem::is_regular_file(library / "styles" / "my_look.style.json"));

    const auto list = runChecked({"style", "list"}, sample.temp.path());
    REQUIRE(list.exitCode == kExitOk);
    CHECK(list.answer.at("result").at("styles").size() == 4);
    CHECK(list.answer.at("result").at("styles").at(3).at("id") == "my_look");

    const auto again = sample.run({"style", "save", "my_look"});
    CHECK(again.exitCode == kExitFailed);
    CHECK(errorCode(again) == "already_exists");
    CHECK(sample.run({"style", "save", "my_look", "--overwrite"}).exitCode == kExitOk);
    CHECK(errorCode(sample.run({"style", "save", "modern"})) == "already_exists");
    CHECK(errorCode(sample.run({"style", "save", "Bad Id"})) == "invalid_value");

    REQUIRE(sample.run({"style", "apply", "cottage"}).exitCode == kExitOk);
    REQUIRE(sample.run({"style", "apply", "my_look"}).exitCode == kExitOk);
    CHECK(readJson(sample, "plan.json").at("roof").at("type") == "sawtooth");
    CHECK(readJson(sample, "project.json").at("materials").at("floor") == "concrete");

    CHECK(errorCode(runChecked({"style", "remove", "modern"}, sample.temp.path())) == "invalid_value");
    REQUIRE(runChecked({"style", "remove", "my_look"}, sample.temp.path()).exitCode == kExitOk);
    CHECK_FALSE(std::filesystem::exists(library / "styles" / "my_look.style.json"));
    CHECK(errorCode(runChecked({"style", "remove", "my_look"}, sample.temp.path())) == "not_found");
}

TEST_CASE("style save without a library says so", "[cli][style]") {
    SettingsReset reset;
    const Sample sample("style-save-nolibrary");
    sample.drawRoomSquare();
    const auto outcome = sample.run({"style", "save", "my_look"});
    CHECK(outcome.exitCode == kExitFailed);
    CHECK(errorCode(outcome) == "no_library");
}

TEST_CASE("room presets lists the four furnishing presets", "[cli][furnish]") {
    SettingsReset reset;
    const plynth::cli::testing::TempFolder temp("room-presets");
    const auto outcome = runChecked({"room", "presets"}, temp.path());
    REQUIRE(outcome.exitCode == kExitOk);
    const auto& presets = outcome.answer.at("result").at("presets");
    REQUIRE(presets.size() >= 4);
    CHECK(presets.at(0).at("id") == "bedroom");
    CHECK(presets.at(1).at("id") == "living_room");
    CHECK(presets.at(1).at("room_type") == "living");
    CHECK(presets.at(1).at("slots").at(0).at("id") == "tv");
    CHECK(presets.at(1).at("slots").at(1).at("where") == "in_front");
    CHECK(presets.at(1).at("slots").at(1).at("target") == "tv");
}

TEST_CASE("room furnish fills a room from the library as editable items", "[cli][furnish]") {
    SettingsReset reset;
    const Sample sample("room-furnish");
    sample.drawRoomSquare();
    makeLibrary(sample);
    const auto outcome = sample.run({"room", "furnish", "r1"});
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(outcome.answer.at("command") == "room furnish");
    const auto& result = outcome.answer.at("result");
    CHECK(result.at("room") == "r1");
    CHECK(result.at("preset") == "living_room");
    const auto& placed = result.at("placed");
    REQUIRE(placed.size() >= 2);
    std::vector<std::string> slots;
    for (const auto& item : placed) {
        slots.push_back(item.at("slot").get<std::string>());
        CHECK(item.at("id").get<std::string>().starts_with("i"));
    }
    CHECK(std::ranges::find(slots, "tv") != slots.end());
    CHECK(std::ranges::find(slots, "sofa") != slots.end());

    const auto plan = readJson(sample, "plan.json");
    CHECK(plan.at("floors").at(0).at("items").size() == placed.size());

    // The items are ordinary items: one can be moved and removed.
    const std::string id = placed.at(0).at("id");
    CHECK(sample.run({"item", "rotate", id, "--by", "90"}).exitCode == kExitOk);
    CHECK(sample.run({"item", "remove", id}).exitCode == kExitOk);
}

TEST_CASE("room furnish refuses what cannot be done and changes nothing", "[cli][furnish]") {
    SettingsReset reset;
    const Sample sample("room-furnish-refused");
    sample.drawRoomSquare();
    const std::string before = readFile(sample.folder / "plan.json");
    CHECK(errorCode(sample.run({"room", "furnish", "r1"})) == "no_library");

    makeLibrary(sample);
    CHECK(errorCode(sample.run({"room", "furnish", "r9"})) == "not_found");
    CHECK(errorCode(sample.run({"room", "furnish", "r1", "--preset", "ballroom"})) == "not_found");
    CHECK(sample.run({"room", "furnish"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"room", "furnish", "r1", "--seed", "-1"})) == "invalid_value");
    // The library has no beds or wardrobes, so a bedroom preset places nothing. (A kitchen would still get its table.)
    const auto bedroom = sample.run({"room", "furnish", "r1", "--preset", "bedroom"});
    CHECK(bedroom.exitCode == kExitFailed);
    CHECK(errorCode(bedroom) == "invalid_value");
    CHECK(bedroom.answer.at("error").at("message").get<std::string>().find("bed") != std::string::npos);
    CHECK(before == readFile(sample.folder / "plan.json"));
}

TEST_CASE("select list finds openings by the side of the house, type and id", "[cli][select]") {
    SettingsReset reset;
    const Sample sample("select-list");
    sample.drawRoomSquare();
    addOpenings(sample);

    const auto north = sample.run({"select", "list", "--kind", "opening", "--side", "north"});
    REQUIRE(north.exitCode == kExitOk);
    CHECK(north.answer.at("command") == "select list");
    CHECK(partIds(north) == std::vector<std::string>{"o1"});
    CHECK(north.answer.at("result").at("count") == 1);
    CHECK(north.answer.at("result").at("parts").at(0).at("side") == "north");
    CHECK(partIds(sample.run({"select", "list", "--kind", "opening", "--side", "south"})) == std::vector<std::string>{"o2"});
    CHECK(partIds(sample.run({"select", "list", "--kind", "opening", "--side", "east"})) == std::vector<std::string>{"o3"});
    CHECK(partIds(sample.run({"select", "list", "--kind", "opening", "--type", "window"})) ==
          std::vector<std::string>{"o1", "o2"});
    CHECK(partIds(sample.run({"select", "list", "--kind", "opening", "--room", "r1", "--id", "o3", "--id", "o1"})) ==
          std::vector<std::string>{"o1", "o3"});
    CHECK(partIds(sample.run({"select", "list", "--kind", "wall", "--side", "west"})) == std::vector<std::string>{"w4"});
    CHECK(partIds(sample.run({"select", "list", "--kind", "room", "--type", "living"})) == std::vector<std::string>{"r1"});
}

TEST_CASE("select list follows the project's north", "[cli][select]") {
    SettingsReset reset;
    const Sample sample("select-north");
    sample.drawRoomSquare();
    addOpenings(sample);
    auto project = readJson(sample, "project.json");
    project["lighting"]["sun"]["north"] = 90.0;
    std::ofstream(sample.folder / "project.json", std::ios::binary) << project.dump(2);

    // With north at 90 degrees the right wall faces north and the bottom wall faces east.
    CHECK(partIds(sample.run({"select", "list", "--kind", "opening", "--side", "north"})) == std::vector<std::string>{"o3"});
    const auto east = sample.run({"select", "list", "--kind", "opening", "--side", "east"});
    CHECK(partIds(east) == std::vector<std::string>{"o2"});
    CHECK_THAT(east.answer.at("result").at("north").get<double>(), WithinAbs(90.0, 1e-9));
}

TEST_CASE("select set changes every matching part in one step and saves", "[cli][select]") {
    SettingsReset reset;
    const Sample sample("select-set");
    sample.drawRoomSquare();
    addOpenings(sample);

    const std::string before = readFile(sample.folder / "plan.json");
    const auto dry = sample.run({"select", "set", "--kind", "opening", "--type", "window", "--width", "1.6", "--dry-run"});
    REQUIRE(dry.exitCode == kExitOk);
    CHECK(dry.answer.at("result").at("changed") == false);
    CHECK(dry.answer.at("result").at("count") == 2);
    CHECK(before == readFile(sample.folder / "plan.json"));

    const auto set = sample.run({"select", "set", "--kind", "opening", "--type", "window", "--width", "1.6", "--sill", "1"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("command") == "select set");
    CHECK(set.answer.at("result").at("changed") == true);
    CHECK(partIds(set) == std::vector<std::string>{"o1", "o2"});
    const auto plan = readJson(sample, "plan.json");
    for (const auto& opening : plan.at("floors").at(0).at("openings")) {
        if (opening.at("type") == "window") {
            CHECK_THAT(opening.at("width").get<double>(), WithinAbs(1.6, 1e-9));
            CHECK_THAT(opening.at("sill").get<double>(), WithinAbs(1.0, 1e-9));
        } else {
            CHECK_THAT(opening.at("width").get<double>(), WithinAbs(0.9, 1e-9));
        }
    }

    const auto toDoor = sample.run({"select", "set", "--kind", "opening", "--side", "south", "--to-type", "door", "--to-asset", "door_b"});
    REQUIRE(toDoor.exitCode == kExitFailed); // no library yet, the asset cannot be checked
    CHECK(errorCode(toDoor) == "no_library");
    makeLibrary(sample);
    const auto again = sample.run({"select", "set", "--kind", "opening", "--side", "south", "--to-type", "door", "--to-asset", "door_b"});
    REQUIRE(again.exitCode == kExitOk);
    const auto& part = again.answer.at("result").at("parts").at(0);
    CHECK(part.at("type") == "door");
    CHECK(part.at("asset") == "door_b");

    const auto walls = sample.run({"select", "set", "--kind", "wall", "--side", "north", "--thickness", "0.3"});
    REQUIRE(walls.exitCode == kExitOk);
    CHECK_THAT(readJson(sample, "plan.json").at("floors").at(0).at("walls").at(0).at("thickness").get<double>(), WithinAbs(0.3, 1e-9));
}

TEST_CASE("select set refuses a bad rule or change and changes nothing", "[cli][select]") {
    SettingsReset reset;
    const Sample sample("select-set-refused");
    sample.drawRoomSquare();
    addOpenings(sample);
    const std::string before = readFile(sample.folder / "plan.json");

    CHECK(sample.run({"select", "list"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"select", "list", "--kind", "sofa"})) == "invalid_value");
    CHECK(errorCode(sample.run({"select", "list", "--kind", "opening", "--side", "up"})) == "invalid_value");
    CHECK(errorCode(sample.run({"select", "list", "--kind", "item", "--side", "north"})) == "invalid_value");
    CHECK(errorCode(sample.run({"select", "list", "--kind", "opening", "--floor", "f9"})) == "not_found");

    const auto nothing = sample.run({"select", "set", "--kind", "opening", "--side", "north"});
    CHECK(nothing.exitCode == kExitBadArguments);
    const auto wrong = sample.run({"select", "set", "--kind", "wall", "--width", "1"});
    CHECK(wrong.exitCode == kExitBadArguments);
    const auto none = sample.run({"select", "set", "--kind", "opening", "--side", "west", "--width", "1"});
    CHECK(none.exitCode == kExitFailed);
    CHECK(errorCode(none) == "not_found");
    const auto huge = sample.run({"select", "set", "--kind", "opening", "--type", "window", "--width", "9"});
    CHECK(huge.exitCode == kExitFailed);
    CHECK(errorCode(huge) == "invalid_value");
    CHECK(before == readFile(sample.folder / "plan.json"));
}

TEST_CASE("every new command appears in help", "[cli][select]") {
    const auto outcome = runChecked({"help"});
    std::vector<std::string> words;
    for (const auto& command : outcome.answer.at("result").at("commands")) {
        words.push_back(command.at("command").get<std::string>());
    }
    for (const char* name : {"style list", "style show", "style apply", "style save", "style remove", "room furnish", "room presets",
                             "select list", "select set"}) {
        INFO(name);
        CHECK(std::ranges::find(words, name) != words.end());
    }
}

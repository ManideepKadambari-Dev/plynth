#include "FakeBlender.h"
#include "SampleProject.h"
#include "SettingsGuard.h"

#include <plynth/core/ProjectFiles.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::installFakeBlender;
using plynth::cli::testing::runChecked;
using plynth::cli::testing::Sample;
using plynth::cli::testing::TempFolder;
using plynth::cli::testing::utf8;

namespace {

using SettingsReset = plynth::cli::testing::GuardedSettingsReset;

// The warning codes of an answer.
std::vector<std::string> warningCodes(const plynth::cli::testing::Outcome& outcome) {
    std::vector<std::string> codes;
    if (outcome.answer.contains("warnings")) {
        for (const auto& warning : outcome.answer.at("warnings")) codes.push_back(warning.at("code").get<std::string>());
    }
    return codes;
}

// Says whether a list holds a text.
bool holds(const std::vector<std::string>& list, const std::string& text) {
    return std::find(list.begin(), list.end(), text) != list.end();
}

// Makes a library in temp, set in the settings, and imports pendant.obj named "Rattan pendant" with the fake Blender,
// which finds every ceiling lamp stored upside down. Returns the import and the fake's path.
std::pair<plynth::cli::testing::Outcome, std::filesystem::path> importPendant(const TempFolder& temp,
                                                                            std::vector<std::string> extra = {}) {
    REQUIRE(runChecked({"library", "init", utf8(temp.path() / "Library"), "--use"}).exitCode == kExitOk);
    const auto fake = installFakeBlender(temp.path() / "fb", "5.2.0");
    const auto model = temp.path() / "in" / "pendant.obj";
    std::filesystem::create_directories(model.parent_path());
    std::ofstream(model, std::ios::binary) << "o thing\n";
    std::vector<std::string> args = {"assets", "import", utf8(model), "--name", "Rattan pendant", "--blender", utf8(fake)};
    args.insert(args.end(), extra.begin(), extra.end());
    const auto outcome = runChecked(args);
    REQUIRE(outcome.exitCode == kExitOk);
    return {outcome, fake};
}

}

TEST_CASE("assets import turns a ceiling lamp it is sure of", "[cli][mount]") {
    SettingsReset reset;
    TempFolder temp("mount-import");
    const auto [imported, fake] = importPendant(temp);
    const auto& mount = imported.answer.at("result").at("mount");
    CHECK(mount.at("kind") == "ceiling");
    CHECK(mount.at("face") == "top");
    CHECK(mount.at("applied") == nlohmann::json::array({0, 180, 0}));
    CHECK(mount.at("needs_turn") == false);
    CHECK(mount.at("unsure") == false);
    CHECK(mount.at("turn_command").is_null());
    CHECK_FALSE(imported.answer.at("result").contains("mount_preview"));
    CHECK_FALSE(holds(warningCodes(imported), "mount_not_turned"));
    const auto info = runChecked({"assets", "info", "pendant"});
    CHECK(info.answer.at("result").at("mount").at("face") == "top");
}

TEST_CASE("assets import --keep-orientation only proposes the turn", "[cli][mount]") {
    SettingsReset reset;
    TempFolder temp("mount-keep");
    const auto [imported, fake] = importPendant(temp, {"--keep-orientation"});
    const auto& result = imported.answer.at("result");
    CHECK(result.at("mount").at("face") == "bottom");
    CHECK(result.at("mount").at("needs_turn") == true);
    CHECK(result.at("mount").at("unsure") == false);
    CHECK(result.at("mount").at("turn_command") == "plynth assets mount pendant --apply");
    CHECK(std::filesystem::is_regular_file(plynth::pathFromUtf8(result.at("mount_preview").get<std::string>())));
    CHECK(holds(warningCodes(imported), "mount_not_turned"));
}

TEST_CASE("assets mount shows the mounting face and --apply turns the asset", "[cli][mount]") {
    SettingsReset reset;
    TempFolder temp("mount-check");
    const auto [imported, fake] = importPendant(temp, {"--keep-orientation"});
    const auto checked = runChecked({"assets", "mount", "pendant", "--blender", utf8(fake)});
    REQUIRE(checked.exitCode == kExitOk);
    CHECK(checked.answer.at("result").at("mount").at("face") == "bottom");
    CHECK(checked.answer.at("result").at("mount").at("turns") == nlohmann::json::array({0, 180, 0}));
    CHECK(checked.answer.at("result").at("turned") == false);
    CHECK(checked.answer.at("result").at("mount_preview").is_string());
    CHECK(checked.answer.at("result").at("items_updated") == 0);

    const auto applied = runChecked({"assets", "mount", "pendant", "--apply", "--blender", utf8(fake)});
    REQUIRE(applied.exitCode == kExitOk);
    const auto& result = applied.answer.at("result");
    CHECK(result.at("turned") == true);
    CHECK(result.at("turns").at("y") == 180);
    CHECK(result.at("mount").at("face") == "top");
    CHECK(result.at("mount").at("needs_turn") == false);
    CHECK(result.at("mount_preview").is_null());
}

TEST_CASE("assets mount refuses bad requests", "[cli][mount]") {
    SettingsReset reset;
    TempFolder temp("mount-bad");
    const auto [imported, fake] = importPendant(temp);
    const auto blender = utf8(fake);
    CHECK(errorCode(runChecked({"assets", "mount", "pendant", "--kind", "floor", "--blender", blender})) == "invalid_value");
    CHECK(errorCode(runChecked({"assets", "mount", "pendant", "--kind", "unknown", "--blender", blender})) == "invalid_value");
    CHECK(errorCode(runChecked({"assets", "mount", "pendant", "--update-items", "--blender", blender})) == "bad_arguments");
    CHECK(errorCode(runChecked({"assets", "mount", "nothing", "--blender", blender})) == "not_found");
}

TEST_CASE("an item hung on a wall by the wrong face warns wrong_mount", "[cli][mount]") {
    SettingsReset reset;
    const Sample sample("mount-wrong");
    importPendant(sample.temp, {"--keep-orientation"});
    sample.drawSquare();
    const auto placed = sample.run({"place", "pendant", "--wall", "w1"});
    REQUIRE(placed.exitCode == kExitOk);
    CHECK(holds(warningCodes(placed), "wrong_mount"));
}

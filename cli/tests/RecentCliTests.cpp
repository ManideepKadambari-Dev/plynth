#include "FakeBlender.h"
#include "SampleProject.h"
#include "SettingsGuard.h"

#include <plynth/core/EditSession.h>
#include <plynth/core/Settings.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::runChecked;
using plynth::cli::testing::Sample;
using plynth::cli::testing::TempFolder;
using plynth::cli::testing::utf8;

namespace {

using SettingsReset = plynth::cli::testing::GuardedSettingsReset;

// Saves a recent list with a project that exists and one whose folder is gone.
void writeRecent(const std::filesystem::path& here, const std::filesystem::path& gone) {
    plynth::MachineSettings settings;
    plynth::addRecentProject(settings, gone, "Gone", plynth::sessionNow());
    plynth::addRecentProject(settings, here, "Flat", plynth::sessionNow());
    plynth::cli::testing::requireSafeSettings("saving settings");
    REQUIRE(plynth::saveSettings(settings).ok());
}

}

TEST_CASE("project recent lists the projects with an exists flag", "[cli][project]") {
    SettingsReset reset;
    const TempFolder temp("recent-list");
    const auto empty = runChecked({"project", "recent"});
    REQUIRE(empty.exitCode == kExitOk);
    CHECK(empty.answer.at("result").at("count") == 0);

    const auto here = temp.path() / "flat";
    std::filesystem::create_directories(here);
    writeRecent(here, temp.path() / "gone");
    const auto listed = runChecked({"project", "recent"});
    REQUIRE(listed.exitCode == kExitOk);
    const auto& projects = listed.answer.at("result").at("projects");
    REQUIRE(projects.size() == 2);
    CHECK(projects.at(0).at("name") == "Flat");
    CHECK(projects.at(0).at("path") == utf8(here));
    CHECK(projects.at(0).at("exists") == true);
    CHECK(projects.at(0).at("last_opened").is_string());
    CHECK(projects.at(1).at("name") == "Gone");
    CHECK(projects.at(1).at("exists") == false);
}

TEST_CASE("project recent --remove takes one entry off and keeps the folder", "[cli][project]") {
    SettingsReset reset;
    const TempFolder temp("recent-remove");
    const auto here = temp.path() / "flat";
    std::filesystem::create_directories(here);
    writeRecent(here, temp.path() / "gone");

    const auto removed = runChecked({"project", "recent", "--remove", utf8(here)});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == utf8(here));
    CHECK(removed.answer.at("result").at("count") == 1);
    CHECK(std::filesystem::exists(here));
    const auto listed = runChecked({"project", "recent"});
    CHECK(listed.answer.at("result").at("projects").at(0).at("name") == "Gone");

    const auto again = runChecked({"project", "recent", "--remove", utf8(here)});
    CHECK(again.exitCode == kExitFailed);
    CHECK(errorCode(again) == "not_found");
}

TEST_CASE("project new, project save-as and session begin add to the recent list", "[cli][project]") {
    SettingsReset reset;
    const Sample sample("recent-cli");
    auto listed = runChecked({"project", "recent"});
    REQUIRE(listed.answer.at("result").at("count") == 1);
    CHECK(listed.answer.at("result").at("projects").at(0).at("path") == utf8(sample.folder));
    CHECK(listed.answer.at("result").at("projects").at(0).at("name") == "flat");

    REQUIRE(sample.run({"project", "info"}).exitCode == kExitOk);
    REQUIRE(sample.run({"scale", "set", "--pixels-per-metre", "100"}).exitCode == kExitOk);
    CHECK(runChecked({"project", "recent"}).answer.at("result").at("count") == 1);

    const auto copy = sample.temp.path() / "copy";
    REQUIRE(sample.run({"project", "save-as", utf8(copy)}).exitCode == kExitOk);
    listed = runChecked({"project", "recent"});
    REQUIRE(listed.answer.at("result").at("count") == 2);
    CHECK(listed.answer.at("result").at("projects").at(0).at("path") == utf8(copy));

    REQUIRE(sample.run({"session", "begin"}).exitCode == kExitOk);
    listed = runChecked({"project", "recent"});
    REQUIRE(listed.answer.at("result").at("count") == 2);
    CHECK(listed.answer.at("result").at("projects").at(0).at("path") == utf8(sample.folder));
    REQUIRE(sample.run({"session", "end"}).exitCode == kExitOk);
}

TEST_CASE("build open --dry-run names the build file and the Blender and starts nothing", "[cli][build]") {
    SettingsReset reset;
    const Sample sample("build-open-dry");
    const auto none = sample.run({"build", "open", "--dry-run"});
    REQUIRE(none.exitCode == kExitFailed);
    CHECK(errorCode(none) == "not_found");

    std::filesystem::create_directories(sample.folder / "build");
    std::ofstream(sample.folder / "build" / "building.blend") << "blend";
    const auto fake = plynth::cli::testing::installFakeBlender(sample.temp.path() / "fb", "5.2.0");
    const auto opened = sample.run({"build", "open", "--dry-run", "--blender", utf8(fake)});
    REQUIRE(opened.exitCode == kExitOk);
    const auto& result = opened.answer.at("result");
    CHECK(result.at("blend_file") == utf8(sample.folder / "build" / "building.blend"));
    CHECK(result.at("blender") == utf8(fake));
    CHECK(result.at("started") == false);
    CHECK(result.at("dry_run") == true);

    const auto missing = sample.run({"build", "open", "--dry-run", "--blender", utf8(sample.temp.path() / "no.exe")});
    CHECK(missing.exitCode == kExitFailed);
    CHECK(errorCode(missing) == "blender_not_found");
}

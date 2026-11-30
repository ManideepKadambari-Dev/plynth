#include "TestSupport.h"

#include <plynth/core/RecentProjects.h>

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>

using namespace plynth;
namespace fs = std::filesystem;

namespace {

// The whole text of a file.
std::string slurp(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::stringstream out;
    out << in.rdbuf();
    return out.str();
}

SessionTime at(int seconds)
{
    return SessionTime{std::chrono::seconds(seconds)};
}

}

TEST_CASE("A missing settings file is made with the project", "[core][recent]")
{
    plynth::test::TempDir tmp("recent-new");
    const fs::path file = tmp.path() / "settings.json";
    REQUIRE(noteRecentProject(file, tmp.path() / "Flat", "Flat", at(100)).ok());
    const SettingsLoad load = loadSettings(file);
    REQUIRE(load.status.ok());
    REQUIRE(load.settings.recentProjects.size() == 1);
    CHECK(load.settings.recentProjects[0].name == "Flat");
    CHECK(load.settings.recentProjects[0].lastOpened == at(100));
}

TEST_CASE("Noting a project again moves it to the top and keeps the other settings", "[core][recent]")
{
    plynth::test::TempDir tmp("recent-move");
    const fs::path file = tmp.path() / "settings.json";
    MachineSettings start;
    start.blender = tmp.path() / "blender.exe";
    start.keepImportedZips = true;
    start.triangleWarning = 1234;
    start.updateCheck = false;
    start.sidePanelOpen = false;
    start.sidePanelWidth = 300;
    REQUIRE(saveSettings(start, file).ok());

    REQUIRE(noteRecentProject(file, tmp.path() / "A", "A", at(10)).ok());
    REQUIRE(noteRecentProject(file, tmp.path() / "B", "B", at(20)).ok());
    REQUIRE(noteRecentProject(file, tmp.path() / "A", "A again", at(30)).ok());

    const SettingsLoad load = loadSettings(file);
    REQUIRE(load.status.ok());
    REQUIRE(load.settings.recentProjects.size() == 2);
    CHECK(load.settings.recentProjects[0].name == "A again");
    CHECK(load.settings.recentProjects[1].name == "B");
    CHECK(load.settings.blender == start.blender);
    CHECK(load.settings.keepImportedZips);
    CHECK(load.settings.triangleWarning == 1234);
    CHECK_FALSE(load.settings.updateCheck);
    CHECK_FALSE(load.settings.sidePanelOpen);
    CHECK(load.settings.sidePanelWidth == 300);
}

TEST_CASE("A settings file that cannot be read is never written", "[core][recent]")
{
    plynth::test::TempDir tmp("recent-bad");
    const fs::path file = tmp.path() / "settings.json";
    { std::ofstream(file) << "{ this is not json"; }
    const std::string before = slurp(file);

    const Status s = noteRecentProject(file, tmp.path() / "Flat", "Flat", at(1));
    CHECK(s.code == ErrorCode::BadFile);
    CHECK(slurp(file) == before);

    bool called = false;
    const Status s2 = editRecentProjects(file, [&](MachineSettings&) { called = true; return true; });
    CHECK_FALSE(s2.ok());
    CHECK_FALSE(called);
    CHECK(slurp(file) == before);
}

TEST_CASE("A newer settings file is left alone", "[core][recent]")
{
    plynth::test::TempDir tmp("recent-newer");
    const fs::path file = tmp.path() / "settings.json";
    { std::ofstream(file) << R"({"format": "plynth-settings", "version": 99})"; }
    const std::string before = slurp(file);
    CHECK(noteRecentProject(file, tmp.path() / "Flat", "Flat", at(1)).code == ErrorCode::UnsupportedVersion);
    CHECK(slurp(file) == before);
}

TEST_CASE("A change that returns false writes nothing and reports the list read", "[core][recent]")
{
    plynth::test::TempDir tmp("recent-nochange");
    const fs::path file = tmp.path() / "settings.json";
    REQUIRE(noteRecentProject(file, tmp.path() / "Flat", "Flat", at(5)).ok());
    const std::string before = slurp(file);

    std::vector<RecentProject> recent;
    const Status s = editRecentProjects(file, [](MachineSettings& settings) {
        settings.recentProjects.clear();
        return false;
    }, &recent);
    REQUIRE(s.ok());
    CHECK(slurp(file) == before);
    REQUIRE(recent.size() == 1);
}

TEST_CASE("Removing a project through the edit gives the new list", "[core][recent]")
{
    plynth::test::TempDir tmp("recent-remove");
    const fs::path file = tmp.path() / "settings.json";
    REQUIRE(noteRecentProject(file, tmp.path() / "A", "A", at(5)).ok());
    REQUIRE(noteRecentProject(file, tmp.path() / "B", "B", at(6)).ok());

    std::vector<RecentProject> recent;
    const Status s = editRecentProjects(file, [&](MachineSettings& settings) {
        return removeRecentProject(settings, tmp.path() / "A");
    }, &recent);
    REQUIRE(s.ok());
    REQUIRE(recent.size() == 1);
    CHECK(recent[0].name == "B");
    CHECK(loadSettings(file).settings.recentProjects.size() == 1);
}

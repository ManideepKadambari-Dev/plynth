#include "FakeBlender.h"
#include "TestSupport.h"

#include <plynth/core/OpenInBlender.h>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <fstream>

using namespace plynth;
namespace fs = std::filesystem;

namespace {

// A project folder, with a build file when asked.
fs::path makeProject(const fs::path& root, bool withBuild)
{
    const fs::path project = root / "Flat";
    fs::create_directories(project / "build");
    std::ofstream(project / "project.json") << "{}\n";
    if (withBuild) std::ofstream(project / "build" / "building.blend") << "blend";
    return project;
}

// A stand in for the program starter that records the call.
struct Recorder {
    int calls = 0;
    fs::path program;
    std::vector<std::wstring> arguments;
    Status answer;

    DetachedStart starter()
    {
        return [this](const fs::path& p, const std::vector<std::wstring>& a) {
            ++calls;
            program = p;
            arguments = a;
            return answer;
        };
    }
};

}

TEST_CASE("Opening a build needs a project", "[core][openbuild]")
{
    plynth::test::TempDir tmp("open-noproject");
    Recorder rec;
    const OpenBuildResult r = openBuildInBlender(tmp.path(), MachineSettings{}, std::nullopt, false, rec.starter());
    CHECK(r.status.code == ErrorCode::NotAProject);
    CHECK_FALSE(r.started);
    CHECK(rec.calls == 0);
}

TEST_CASE("Opening a build says when there is no build yet", "[core][openbuild]")
{
    plynth::test::TempDir tmp("open-nobuild");
    const fs::path project = makeProject(tmp.path(), false);
    Recorder rec;
    const OpenBuildResult r = openBuildInBlender(project, MachineSettings{}, std::nullopt, false, rec.starter());
    CHECK(r.status.code == ErrorCode::NotFound);
    CHECK(r.status.message == "There is no build yet. Build the project first.");
    CHECK(rec.calls == 0);
}

TEST_CASE("Opening a build with no usable Blender starts nothing", "[core][openbuild]")
{
    plynth::test::IsolatedUser user("open-noblender");
    const fs::path project = makeProject(user.tmp.path(), true);
    Recorder rec;
    const OpenBuildResult r =
        openBuildInBlender(project, MachineSettings{}, user.tmp.path() / "missing" / "blender.exe", false, rec.starter());
    CHECK(r.status.code == ErrorCode::BlenderNotFound);
    CHECK_FALSE(r.started);
    CHECK(rec.calls == 0);
}

TEST_CASE("A dry run names the file and Blender and starts nothing", "[core][openbuild]")
{
    plynth::test::IsolatedUser user("open-dry");
    const fs::path project = makeProject(user.tmp.path(), true);
    const fs::path blender = plynth::test::makeFakeBlender(user.tmp.path() / "Blender", "5.2.0");
    Recorder rec;
    const OpenBuildResult r = openBuildInBlender(project, MachineSettings{}, blender, true, rec.starter());
    REQUIRE(r.status.ok());
    CHECK_FALSE(r.started);
    CHECK(rec.calls == 0);
    CHECK(r.blendFile.filename() == "building.blend");
    CHECK(r.blendFile.is_absolute());
    CHECK(fs::equivalent(r.blendFile, project / "build" / "building.blend"));
    CHECK(fs::equivalent(r.blender, blender));
}

TEST_CASE("Opening a build starts Blender on the file", "[core][openbuild]")
{
    plynth::test::IsolatedUser user("open-start");
    const fs::path project = makeProject(user.tmp.path(), true);
    const fs::path blender = plynth::test::makeFakeBlender(user.tmp.path() / "Blender", "5.2.0");
    Recorder rec;
    const OpenBuildResult r = openBuildInBlender(project, MachineSettings{}, blender, false, rec.starter());
    REQUIRE(r.status.ok());
    CHECK(r.started);
    REQUIRE(rec.calls == 1);
    CHECK(fs::equivalent(rec.program, blender));
    REQUIRE(rec.arguments.size() == 1);
    CHECK(rec.arguments[0] == r.blendFile.wstring());
}

TEST_CASE("Blender from the settings is used when none is given", "[core][openbuild]")
{
    plynth::test::IsolatedUser user("open-settings");
    plynth::test::ScopedEnv noOverride("PLYNTH_BLENDER", {});
    const fs::path project = makeProject(user.tmp.path(), true);
    MachineSettings settings;
    settings.blender = plynth::test::makeFakeBlender(user.tmp.path() / "Blender", "5.2.0");
    Recorder rec;
    const OpenBuildResult r = openBuildInBlender(project, settings, std::nullopt, true, rec.starter());
    CHECK(r.status.ok());
}

TEST_CASE("A start that fails is reported", "[core][openbuild]")
{
    plynth::test::IsolatedUser user("open-fail");
    const fs::path project = makeProject(user.tmp.path(), true);
    const fs::path blender = plynth::test::makeFakeBlender(user.tmp.path() / "Blender", "5.2.0");
    Recorder rec;
    rec.answer = fail(ErrorCode::BlenderFailed, "Blender could not be started: nope");
    const OpenBuildResult r = openBuildInBlender(project, MachineSettings{}, blender, false, rec.starter());
    CHECK(r.status.code == ErrorCode::BlenderFailed);
    CHECK_FALSE(r.started);
    CHECK(rec.calls == 1);
}

TEST_CASE("startDetached reports a program that is not there", "[core][openbuild]")
{
    plynth::test::TempDir tmp("open-detached");
    const Status s = startDetached(tmp.path() / "no-such-program.exe", {L"x"});
    CHECK(s.code == ErrorCode::BlenderFailed);
    CHECK_FALSE(s.message.empty());
}

TEST_CASE("Opening a build again reuses the Blender check while blender.exe is unchanged", "[core][openbuild][openinblender]")
{
    plynth::test::IsolatedUser user("open-cache");
    const fs::path project = makeProject(user.tmp.path(), true);
    const fs::path blender = plynth::test::makeFakeBlender(user.tmp.path() / "Blender", "5.2.0");
    Recorder rec;
    REQUIRE(openBuildInBlender(project, MachineSettings{}, blender, true, rec.starter()).status.ok());

    // The fake now says it is far too old, but blender.exe itself did not change, so the first answer stands.
    std::ofstream(blender.parent_path() / "fake_version.txt", std::ios::trunc) << "1.0.0";
    REQUIRE(openBuildInBlender(project, MachineSettings{}, blender, true, rec.starter()).status.ok());

    // A new write time means a new blender.exe, so it is asked again.
    fs::last_write_time(blender, fs::last_write_time(blender) + std::chrono::hours(1));
    CHECK_FALSE(openBuildInBlender(project, MachineSettings{}, blender, true, rec.starter()).status.ok());
    CHECK(rec.calls == 0);
}

TEST_CASE("Saving the settings or forgetting the choice makes Open in Blender check again", "[core][openbuild][openinblender]")
{
    plynth::test::IsolatedUser user("open-forget");
    const fs::path project = makeProject(user.tmp.path(), true);
    const fs::path blender = plynth::test::makeFakeBlender(user.tmp.path() / "Blender", "5.2.0");
    Recorder rec;
    REQUIRE(openBuildInBlender(project, MachineSettings{}, blender, true, rec.starter()).status.ok());
    std::ofstream(blender.parent_path() / "fake_version.txt", std::ios::trunc) << "1.0.0";
    REQUIRE(openBuildInBlender(project, MachineSettings{}, blender, true, rec.starter()).status.ok());

    forgetBlenderChoice();
    CHECK_FALSE(openBuildInBlender(project, MachineSettings{}, blender, true, rec.starter()).status.ok());

    std::ofstream(blender.parent_path() / "fake_version.txt", std::ios::trunc) << "5.2.0";
    REQUIRE(openBuildInBlender(project, MachineSettings{}, blender, true, rec.starter()).status.ok());
    std::ofstream(blender.parent_path() / "fake_version.txt", std::ios::trunc) << "1.0.0";
    REQUIRE(saveSettings(MachineSettings{}, user.tmp.path() / "settings-saved.json").ok());
    CHECK_FALSE(openBuildInBlender(project, MachineSettings{}, blender, true, rec.starter()).status.ok());
    CHECK(rec.calls == 0);
}

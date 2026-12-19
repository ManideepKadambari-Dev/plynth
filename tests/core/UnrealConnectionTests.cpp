#include "FakeUnrealEditor.h"
#include "TestSupport.h"

#include <plynth/core/ProjectFiles.h>
#include <plynth/core/UnrealConnection.h>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// A folder of the test with its own process file, so only its fake editors are seen.
struct ConnectionFixture {
    explicit ConnectionFixture(const std::string& tag)
        : tmp(tag), processes("PLYNTH_UNREAL_PROCESSES", pathToUtf8(tmp.path() / "unreal-processes.json"))
    {
    }
    TempDir tmp;
    ScopedEnv processes;
};

std::vector<std::pair<std::string, std::string>> printTwo(const std::string&)
{
    return {{"Info", "Plynth: step one"}, {"Warning", "Plynth: careful"}};
}

}

TEST_CASE("a command line gives the project it opens", "[core][unreal][connection]")
{
    CHECK(uprojectFromCommandLine(LR"("C:\UE\Engine\Binaries\Win64\UnrealEditor.exe" "D:\Games\My Game\MyGame.uproject" -log)") ==
          fs::path(L"D:\\Games\\My Game\\MyGame.uproject"));
    CHECK(uprojectFromCommandLine(LR"(C:\UE\UnrealEditor.exe D:\G\A.UPROJECT)") == fs::path(L"D:\\G\\A.UPROJECT"));
    CHECK(uprojectFromCommandLine(LR"("C:\UE\UnrealEditor.exe")").empty());
    CHECK(uprojectFromCommandLine(LR"("C:\Games\x.uproject\UnrealEditor.exe" -game)").empty());
}

TEST_CASE("the editors of a process list carry their project, engine version and session", "[core][unreal][connection]")
{
    TempDir tmp("unreal-processes");
    const fs::path engine = tmp.path() / "UE_5.9";
    fs::create_directories(engine / "Engine" / "Build");
    std::ofstream(engine / "Engine" / "Build" / "Build.version") << R"({"MajorVersion": 5, "MinorVersion": 9, "PatchVersion": 2})";
    const fs::path project = tmp.path() / "Game";
    fs::create_directories(project / "Saved" / "PlynthLink");
    std::ofstream(project / "Saved" / "PlynthLink" / "link.json")
        << R"({"format": "plynth-link-connection", "version": 1, "pid": 41, "port": 6790, "token": "abc"})";
    const fs::path exe = engine / "Engine" / "Binaries" / "Win64" / "UnrealEditor.exe";
    const std::wstring withProject = L"\"" + exe.wstring() + L"\" \"" + (project / "Game.uproject").wstring() + L"\"";
    const std::vector<UnrealProcess> processes = {{41, exe, withProject}, {42, exe, withProject}, {43, exe, L"\"" + exe.wstring() + L"\""}};
    const std::vector<UnrealEditorNode> editors = unrealEditorsFromProcesses(processes);
    REQUIRE(editors.size() == 2);
    CHECK(editors[0].nodeId == "41");
    CHECK(editors[0].projectName == "Game");
    CHECK(editors[0].projectRoot == project);
    CHECK(editors[0].engineVersion == "5.9.2");
    CHECK(editors[0].engineRoot == engine);
    CHECK(editors[0].port == 6790);
    CHECK(editors[0].token == "abc");
    // link.json names another process, so the second editor has no session.
    CHECK(editors[1].port == 0);
    CHECK(editors[1].token.empty());
}

TEST_CASE("a broken or missing link file gives no session", "[core][unreal][connection]")
{
    TempDir tmp("unreal-link-file");
    CHECK(readUnrealLinkFile(tmp.path()).status.code == ErrorCode::NotFound);
    fs::create_directories(tmp.path() / "Saved" / "PlynthLink");
    std::ofstream(tmp.path() / "Saved" / "PlynthLink" / "link.json") << R"({"format": "other", "port": 1})";
    CHECK(readUnrealLinkFile(tmp.path()).status.code == ErrorCode::BadFile);
}

TEST_CASE("the open editors are found through the process list and answer a ping", "[core][unreal][connection]")
{
    ConnectionFixture f("unreal-find");
    CHECK(findUnrealEditors(std::chrono::milliseconds(500)).editors.empty());
    FakeUnrealEditor game(7101, "Game", printTwo);
    FakeUnrealEditor bare(7102, "Bare", printTwo, false);
    REQUIRE(game.ready());
    const UnrealDiscovery found = findUnrealEditors(std::chrono::milliseconds(2000));
    REQUIRE(found.status.ok());
    REQUIRE(found.editors.size() == 2);
    CHECK(found.editors[0].projectName == "Game");
    CHECK(found.editors[0].port == 7101);
    CHECK(found.editors[0].protocol == 1);
    CHECK(found.editors[0].pluginVersion == "0.7.0");
    CHECK(found.editors[0].engineVersion == "5.9.0");
    CHECK(found.editors[1].projectName == "Bare");
    CHECK(found.editors[1].port == 0);
}

TEST_CASE("a command runs through the plugin and its output lines come back in order", "[core][unreal][connection]")
{
    ConnectionFixture f("unreal-run");
    FakeUnrealEditor game(7103, "Game", printTwo);
    REQUIRE(game.ready());
    std::vector<std::string> streamed;
    const UnrealCommandResult ran = runUnrealCommand(game.node(), "\"C:/s/plynth_link.py\" \"C:/w/job.json\"", UnrealExecMode::ExecuteFile,
                                                     std::chrono::seconds(10), {}, [&](const std::string& line) { streamed.push_back(line); });
    REQUIRE(ran.status.ok());
    CHECK(ran.success);
    CHECK(ran.result == "None");
    CHECK(ran.output == std::vector<std::string>{"Info: Plynth: step one", "Warning: Plynth: careful"});
    CHECK(streamed == ran.output);
    CHECK(game.lastCommand() == "\"C:/s/plynth_link.py\" \"C:/w/job.json\"");
    CHECK(game.commands() == 1);
}

TEST_CASE("a request without the session token is refused and runs nothing", "[core][unreal][connection]")
{
    ConnectionFixture f("unreal-token");
    FakeUnrealEditor game(7104, "Game", printTwo);
    REQUIRE(game.ready());
    UnrealEditorNode wrong = game.node();
    wrong.token = "not-the-token";
    const UnrealCommandResult ran = runUnrealCommand(wrong, "print(1)", UnrealExecMode::ExecuteStatement, std::chrono::seconds(5));
    CHECK(ran.status.code == ErrorCode::EngineFailed);
    CHECK(ran.status.message.find("token") != std::string::npos);
    CHECK(game.commands() == 0);
    CHECK(game.refused() == 1);
    CHECK(pingUnrealEditor(wrong, std::chrono::milliseconds(2000)).code == ErrorCode::EngineFailed);
    CHECK(game.refused() == 2);
}

TEST_CASE("an editor with no session or no listener is not reached", "[core][unreal][connection]")
{
    UnrealEditorNode none;
    none.projectName = "Game";
    CHECK(runUnrealCommand(none, "print(1)", UnrealExecMode::ExecuteStatement, std::chrono::seconds(1)).status.code == ErrorCode::EngineNotFound);
    none.port = 7199;
    none.token = "t";
    CHECK(pingUnrealEditor(none, std::chrono::milliseconds(500)).code == ErrorCode::EngineNotFound);
}

TEST_CASE("the execution modes have their wire names", "[core][unreal][connection]")
{
    CHECK(unrealExecModeName(UnrealExecMode::ExecuteFile) == "ExecuteFile");
    CHECK(unrealExecModeName(UnrealExecMode::ExecuteStatement) == "ExecuteStatement");
    CHECK(unrealExecModeName(UnrealExecMode::EvaluateStatement) == "EvaluateStatement");
}

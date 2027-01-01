#include "TestSupport.h"

#include <plynth/core/ProjectFiles.h>
#include <plynth/core/UnrealPlugin.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

void put(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary);
    out << text;
}

std::string read(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

// A plugin source with a module file and an Intermediate folder that must stay behind, and a project.
struct Setup {
    explicit Setup(const std::string& tag = "unreal-plugin") : dir(tag)
    {
        source = dir.path() / "PlynthLink";
        project = dir.path() / "Game";
        put(source / "PlynthLink.uplugin", "{}");
        put(source / "Source" / "PlynthLink" / "Module.cpp", "int x;");
        put(source / "Intermediate" / "junk.txt", "no");
        put(project / "Game.uproject", R"({"FileVersion": 3, "Plugins": [{"Name": "Other", "Enabled": true}]})");
    }

    TempDir dir;
    fs::path source;
    fs::path project;
};

}

TEST_CASE("the plugin is copied into the project and switched on, once", "[core][unreal][plugin]")
{
    Setup s;
    const UnrealPluginResult first = installUnrealPlugin(s.project, "5.9.0", s.source);
    REQUIRE(first.status.ok());
    CHECK(first.installed);
    const fs::path target = s.project / "Plugins" / "PlynthLink";
    CHECK(fs::is_regular_file(target / "PlynthLink.uplugin"));
    CHECK(fs::is_regular_file(target / "Source" / "PlynthLink" / "Module.cpp"));
    CHECK_FALSE(fs::exists(target / "Intermediate"));
    CHECK(fs::is_regular_file(target / ".plynth_plugin_hash"));
    const nlohmann::json uproject = nlohmann::json::parse(read(s.project / "Game.uproject"));
    bool enabled = false;
    for (const auto& entry : uproject["Plugins"]) enabled = enabled || (entry["Name"] == "PlynthLink" && entry["Enabled"] == true);
    CHECK(enabled);
    CHECK(uproject["Plugins"].size() == 3);
    CHECK(first.copied);
    CHECK(first.enabledPlugins == std::vector<std::string>{"PlynthLink", "PythonScriptPlugin"});
    CHECK_FALSE(fs::exists(s.project / "Config"));

    const UnrealPluginResult second = installUnrealPlugin(s.project, "5.9.0", s.source);
    REQUIRE(second.status.ok());
    CHECK_FALSE(second.installed);
}

TEST_CASE("a changed plugin replaces the copy in the project", "[core][unreal][plugin]")
{
    Setup s;
    REQUIRE(installUnrealPlugin(s.project, "5.9", s.source).status.ok());
    put(s.source / "Source" / "PlynthLink" / "Module.cpp", "int y;");
    const UnrealPluginResult again = installUnrealPlugin(s.project, "5.9", s.source);
    REQUIRE(again.status.ok());
    CHECK(again.installed);
    CHECK(read(s.project / "Plugins" / "PlynthLink" / "Source" / "PlynthLink" / "Module.cpp") == "int y;");
}

TEST_CASE("a bad engine version or a missing project is refused in plain words", "[core][unreal][plugin]")
{
    Setup s;
    CHECK(installUnrealPlugin(s.project, "five", s.source).status.code == ErrorCode::InvalidValue);
    CHECK(installUnrealPlugin(s.dir.path() / "Nowhere", "5.9.0", s.source).status.code == ErrorCode::NotFound);
    CHECK(installUnrealPlugin(s.project, "5.9.0", s.dir.path() / "NoPlugin").status.code == ErrorCode::NotFound);
}

TEST_CASE("the plugin state reads missing, installed, off and old, and prebuilt only with the module", "[core][unreal][plugin]")
{
    Setup s;
    UnrealPluginState state = unrealPluginState(s.project, "5.9.0", s.source);
    REQUIRE(state.status.ok());
    CHECK(unrealPluginStateName(state) == "missing");
    CHECK_FALSE(state.prebuilt);

    put(s.source / "Prebuilt" / "5.9" / "Binaries" / "Win64" / "UnrealEditor.modules", "{}");
    CHECK_FALSE(unrealPluginState(s.project, "5.9.0", s.source).prebuilt);
    put(s.source / "Prebuilt" / "5.9" / "Binaries" / "Win64" / "UnrealEditor-PlynthLink.dll", "dll");
    CHECK(unrealPluginState(s.project, "5.9.0", s.source).prebuilt);
    CHECK_FALSE(unrealPluginState(s.project, "5.8.0", s.source).prebuilt);

    REQUIRE(installUnrealPlugin(s.project, "5.9.0", s.source).status.ok());
    CHECK(fs::is_regular_file(s.project / "Plugins" / "PlynthLink" / "Binaries" / "Win64" / "UnrealEditor-PlynthLink.dll"));
    state = unrealPluginState(s.project, "5.9.0", s.source);
    CHECK(unrealPluginStateName(state) == "installed");
    CHECK(state.enabled);
    CHECK(state.current);

    put(s.project / "Game.uproject", R"({"FileVersion": 3, "Plugins": [{"Name": "PlynthLink", "Enabled": false}]})");
    CHECK(unrealPluginStateName(unrealPluginState(s.project, "5.9.0", s.source)) == "off");
    put(s.source / "Source" / "PlynthLink" / "Module.cpp", "int z;");
    CHECK(unrealPluginStateName(unrealPluginState(s.project, "5.9.0", s.source)) == "old");
}

TEST_CASE("the plugin state reads the engine version from the project file", "[core][unreal][plugin]")
{
    Setup s;
    put(s.source / "Prebuilt" / "5.9" / "Binaries" / "Win64" / "UnrealEditor-PlynthLink.dll", "dll");
    put(s.project / "Game.uproject", R"({"FileVersion": 3, "EngineAssociation": "5.9"})");
    const UnrealPluginState state = unrealPluginState(s.project, {}, s.source);
    CHECK(state.engineVersion == "5.9");
    CHECK(state.prebuilt);
    REQUIRE(installUnrealPlugin(s.project, {}, s.source).status.ok());
    CHECK(fs::is_regular_file(s.project / "Plugins" / "PlynthLink" / "Binaries" / "Win64" / "UnrealEditor-PlynthLink.dll"));
}

TEST_CASE("a read only project file is refused in plain words and left as it was", "[core][unreal][plugin]")
{
    Setup s;
    const std::string before = read(s.project / "Game.uproject");
    fs::permissions(s.project / "Game.uproject", fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::remove);
    const UnrealPluginResult locked = installUnrealPlugin(s.project, "5.9.0", s.source);
    fs::permissions(s.project / "Game.uproject", fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::add);
    CHECK(locked.status.code == ErrorCode::CannotWrite);
    CHECK(locked.status.message.find("read only") != std::string::npos);
    CHECK(read(s.project / "Game.uproject") == before);
}

TEST_CASE("a project file with Python already on gets only Plynth Link switched on", "[core][unreal][plugin]")
{
    Setup s;
    put(s.project / "Game.uproject", R"({"FileVersion": 3, "Plugins": [{"Name": "PythonScriptPlugin", "Enabled": true}]})");
    const UnrealPluginResult result = installUnrealPlugin(s.project, "5.9.0", s.source);
    REQUIRE(result.status.ok());
    CHECK(result.enabledPlugins == std::vector<std::string>{"PlynthLink"});
    const UnrealPluginResult again = installUnrealPlugin(s.project, "5.9.0", s.source);
    REQUIRE(again.status.ok());
    CHECK_FALSE(again.installed);
    CHECK(again.enabledPlugins.empty());
}

TEST_CASE("the send check names a missing, old or unloaded plugin and passes a loaded one", "[core][unreal][plugin]")
{
    Setup s;
    UnrealEditorNode editor;
    editor.projectRoot = s.project;
    editor.engineVersion = "5.9.0";
    editor.projectName = "Game";
    // The check reads the plugin Plynth ships from the Unreal scripts folder, which holds the link script.
    const fs::path scripts = s.dir.path();
    put(scripts / "plynth_link.py", "# stand in");
    ScopedEnv variable("PLYNTH_UNREAL_SCRIPTS", pathToUtf8(scripts));
    Status status = checkUnrealPluginReady(editor);
    CHECK(status.code == ErrorCode::EnginePluginMissing);
    CHECK(status.message == kUnrealPluginNotInstalled);
    REQUIRE(installUnrealPlugin(s.project, "5.9.0").status.ok());
    status = checkUnrealPluginReady(editor);
    CHECK(status.message == kUnrealPluginNotLoaded);
    editor.port = 7001;
    editor.token = "t";
    editor.protocol = 0;
    CHECK(checkUnrealPluginReady(editor).message == kUnrealPluginOldLoaded);
    editor.protocol = 1;
    CHECK(checkUnrealPluginReady(editor).ok());
    put(s.source / "Source" / "PlynthLink" / "Module.cpp", "int changed;");
    CHECK(checkUnrealPluginReady(editor).message == kUnrealPluginOld);
}

TEST_CASE("the plugin check finds the open editor of a project", "[core][unreal][plugin]")
{
    Setup s;
    put(s.dir.path() / "plynth_link.py", "# stand in");
    ScopedEnv variable("PLYNTH_UNREAL_SCRIPTS", pathToUtf8(s.dir.path()));
    UnrealEditorNode other;
    other.projectRoot = s.dir.path() / "Other";
    UnrealEditorNode mine;
    mine.projectRoot = s.project;
    mine.engineVersion = "5.9.0";
    mine.port = 7002;
    mine.token = "t";
    mine.protocol = 1;
    const UnrealPluginCheck none = checkUnrealPlugin(s.project / "Game.uproject", {other});
    CHECK_FALSE(none.editor.has_value());
    CHECK_FALSE(none.loaded.has_value());
    const UnrealPluginCheck found = checkUnrealPlugin(s.project, {other, mine});
    REQUIRE(found.editor.has_value());
    CHECK(found.loaded == std::optional<bool>(true));
    CHECK(found.state.engineVersion == "5.9.0");
}

TEST_CASE("the plugin works on the open project without picking unless several are open", "[core][unreal][plugin]")
{
    UnrealEditorNode a;
    a.projectRoot = "D:/Games/A";
    a.projectName = "A";
    UnrealEditorNode b;
    b.projectRoot = "D:/Games/B";
    b.projectName = "B";
    CHECK(chooseUnrealProject("D:/Games/C/C.uproject", {}, {a, b}).folder == fs::path("D:/Games/C"));
    CHECK(chooseUnrealProject({}, {}, {a}).folder == a.projectRoot);
    CHECK(chooseUnrealProject({}, "d:\\games\\b\\", {a, b}).folder == b.projectRoot);
    const UnrealProjectChoice several = chooseUnrealProject({}, {}, {a, b});
    CHECK(several.status.code == ErrorCode::InvalidValue);
    CHECK(several.status.message.find("A, B") != std::string::npos);
    CHECK(chooseUnrealProject({}, "D:/Games/Old", {}).folder == fs::path("D:/Games/Old"));
    CHECK(chooseUnrealProject({}, {}, {}).status.code == ErrorCode::NotFound);
}

#include "TestSupport.h"

#include <plynth/core/UnrealPlugin.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>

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
    Setup() : dir("unreal-plugin")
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
    CHECK(uproject["Plugins"].size() == 2);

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

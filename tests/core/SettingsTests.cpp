#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/ProjectFiles.h>
#include <plynth/core/Settings.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <process.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

using namespace plynth;
namespace fs = std::filesystem;

namespace {

// The path of a settings test data file.
fs::path dataFile(const std::string& name)
{
    return fs::path(PLYNTH_TEST_DATA_DIR) / name;
}

// The roaming AppData folder Windows gives this user, or %APPDATA% when Windows gives none.
fs::path roamingAppData()
{
    PWSTR raw = nullptr;
    fs::path folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_DEFAULT, nullptr, &raw)) && raw) folder = raw;
    CoTaskMemFree(raw);
    if (folder.empty()) {
        wchar_t* value = nullptr;
        std::size_t size = 0;
        if (_wdupenv_s(&value, &size, L"APPDATA") == 0 && value) folder = value;
        free(value);
    }
    return folder;
}

}

TEST_CASE("settings round trip", "[core][settings]") {
    plynth::test::TempDir tmp("settings-roundtrip");
    MachineSettings s;
    s.library = fs::path(tmp.path() / "Lib");
    s.projects = fs::path(tmp.path() / "Projects");
    s.blender = fs::path("C:/Blender/blender.exe");
    s.keepImportedZips = true;
    s.triangleWarning = 12345;
    s.setupCheckedVersion = "1.2.3";

    const fs::path file = tmp.path() / "config" / "settings.json";
    plynth::test::requireOk(saveSettings(s, file));
    const SettingsLoad loaded = loadSettings(file);
    plynth::test::requireOk(loaded.status);
    REQUIRE(loaded.exists);
    REQUIRE(loaded.settings == s);
    REQUIRE_FALSE(fs::exists(fs::path(file) += ".tmp"));
}

TEST_CASE("a missing settings file is ok and means first run", "[core][settings]") {
    plynth::test::TempDir tmp("settings-missing");
    const SettingsLoad loaded = loadSettings(tmp.path() / "settings.json");
    REQUIRE(loaded.status.ok());
    REQUIRE_FALSE(loaded.exists);
    REQUIRE(loaded.settings == MachineSettings{});
    REQUIRE_FALSE(loaded.settings.library);
    REQUIRE(loaded.settings.triangleWarning == kDefaultTriangleWarning);
}

TEST_CASE("a settings path that cannot be checked is CannotRead, not a first run", "[core][settings]") {
    plynth::test::TempDir tmp("settings-unreadable");
    const fs::path file = tmp.path() / "settings.json";
    {
        std::ofstream out(file, std::ios::binary);
        out << "{}";
    }
    // The standard library on Windows reports almost nothing as an error, so the failing check is given.
    const FileExistsCheck failing = [](const fs::path&, std::error_code& ec) {
        ec = std::make_error_code(std::errc::permission_denied);
        return false;
    };
    const SettingsLoad load = loadSettings(file, failing);
    REQUIRE(load.status.code == ErrorCode::CannotRead);
    REQUIRE_FALSE(load.exists);
    REQUIRE(load.settings == MachineSettings{});

    const FileExistsCheck missing = [](const fs::path&, std::error_code& ec) {
        ec.clear();
        return false;
    };
    const SettingsLoad first = loadSettings(file, missing);
    REQUIRE(first.status.ok());
    REQUIRE_FALSE(first.exists);

    const SettingsLoad real = loadSettings(file);
    REQUIRE(real.exists);
}

TEST_CASE("settings data files", "[core][settings]") {
    SECTION("a full file") {
        const SettingsLoad l = loadSettings(dataFile("settings-valid.json"));
        plynth::test::requireOk(l.status);
        REQUIRE(l.settings.library == fs::path("D:/Lib"));
        REQUIRE_FALSE(l.settings.projects);
        REQUIRE(l.settings.keepImportedZips);
        REQUIRE(l.settings.triangleWarning == 1000);
        REQUIRE(l.settings.setupCheckedVersion == "0.6.0");
        REQUIRE_FALSE(l.settings.sidePanelOpen);
        REQUIRE(l.settings.sidePanelWidth == 340);
        REQUIRE(l.settings.windows.size() == 1);
        REQUIRE(l.settings.windows.at("assets") == WindowPlace{1940, 80, 900, 700, "DISPLAY2", false});
        REQUIRE_FALSE(l.settings.updateCheck);
        REQUIRE(l.settings.sidePanelTab == "project");
        REQUIRE(l.settings.bottomPanelOpen);
        REQUIRE(l.settings.bottomPanelHeight == 300);
        REQUIRE(l.settings.bottomPanelTab == "build_log");
        REQUIRE(l.settings.railPinned);
        REQUIRE(l.settings.sectionFolds == std::map<std::string, bool>{{"Advanced", false}, {"Asset", true}});
        REQUIRE(l.settings.exportInOwnWindow);
        REQUIRE(l.settings.interfaceScale == 125);
        REQUIRE(l.settings.autosaveSeconds == 90);
        REQUIRE(l.settings.buildEngine == BuildEngine::Blender);
    }
    SECTION("only the required fields takes the defaults") {
        const SettingsLoad l = loadSettings(dataFile("settings-minimal.json"));
        plynth::test::requireOk(l.status);
        REQUIRE(l.settings == MachineSettings{});
    }
    SECTION("an unknown field is bad_file with a pointer") {
        const SettingsLoad l = loadSettings(dataFile("settings-unknown-field.json"));
        REQUIRE(l.status.code == ErrorCode::BadFile);
        REQUIRE(l.status.where == "/colour");
        REQUIRE(l.exists);
    }
    SECTION("version 10 is unsupported_version") {
        const SettingsLoad l = loadSettings(dataFile("settings-version-10.json"));
        REQUIRE(l.status.code == ErrorCode::UnsupportedVersion);
    }
    SECTION("a version 3 file may not carry the engine") {
        const SettingsLoad l = loadSettings(dataFile("settings-v3-with-engine.json"));
        REQUIRE(l.status.code == ErrorCode::BadFile);
        REQUIRE(l.status.where == "/thumbnail_engine");
    }
    SECTION("a bad value points at its field") {
        const SettingsLoad l = loadSettings(dataFile("settings-bad-engine.json"));
        REQUIRE(l.status.code == ErrorCode::BadFile);
        REQUIRE(l.status.where == "/thumbnail_engine");
    }
}

TEST_CASE("bad settings files", "[core][settings]") {
    plynth::test::TempDir tmp("settings-bad");
    const auto writeAndLoad = [&](const std::string& text) {
        const fs::path file = tmp.path() / "settings.json";
        std::ofstream(file, std::ios::binary) << text;
        return loadSettings(file);
    };
    REQUIRE(writeAndLoad("{not json").status.code == ErrorCode::BadFile);
    REQUIRE(writeAndLoad("[]").status.code == ErrorCode::BadFile);
    REQUIRE(writeAndLoad(R"({"format":"other","version":2})").status.where == "/format");
    REQUIRE(writeAndLoad(R"({"format":"plynth-settings"})").status.where == "/version");
    REQUIRE(writeAndLoad(R"({"format":"plynth-settings","version":2,"library":""})").status.where == "/library");
    REQUIRE(writeAndLoad(R"({"format":"plynth-settings","version":2,"triangle_warning":0})").status.where ==
            "/triangle_warning");
    REQUIRE(writeAndLoad(R"({"format":"plynth-settings","version":2,"keep_imported_zips":"yes"})").status.where ==
            "/keep_imported_zips");
    REQUIRE(writeAndLoad(R"({"format":"plynth-settings","version":2,"setup_checked_version":3})").status.where ==
            "/setup_checked_version");
}

TEST_CASE("settingsToJson validates against the schema", "[core][settings][schema]") {
    const auto plain = [](const Json& j) { return nlohmann::json::parse(j.dump()); };
    REQUIRE(plynth::test::schemaProblem("settings.schema.json", plain(settingsToJson(MachineSettings{}))).empty());

    MachineSettings s;
    s.library = fs::path("D:/Library ü");
    s.projects = fs::path("D:/Projects");
    s.blender = fs::path("C:/Program Files/Blender Foundation/Blender 5.2/blender.exe");
    s.keepImportedZips = true;
    s.setupCheckedVersion = "0.6.0";
    REQUIRE(plynth::test::schemaProblem("settings.schema.json", plain(settingsToJson(s))).empty());

    for (const char* name : {"settings-valid.json", "settings-minimal.json"}) {
        INFO(name);
        const auto json = nlohmann::json::parse(plynth::test::readTextFile(dataFile(name)));
        REQUIRE(plynth::test::schemaProblem("settings.schema.json", json).empty());
    }
    for (const char* name : {"settings-unknown-field.json", "settings-version-10.json", "settings-bad-engine.json",
                                  "settings-v3-with-engine.json", "settings-v2.json", "settings-v6.json", "settings-v7.json",
                                  "settings-v8.json"}) {
        INFO(name);
        const auto json = nlohmann::json::parse(plynth::test::readTextFile(dataFile(name)));
        REQUIRE_FALSE(plynth::test::schemaProblem("settings.schema.json", json).empty());
    }
}

TEST_CASE("a version 1 settings file is read and written back as the current version", "[core][settings][migrate]") {
    plynth::test::TempDir tmp("settings-v1");
    const SettingsLoad l = loadSettings(dataFile("settings-v1.json"));
    plynth::test::requireOk(l.status);
    REQUIRE(l.settings.library == fs::path("D:/Lib"));
    REQUIRE(l.settings.triangleWarning == 1000);
    REQUIRE(l.settings.recentProjects.empty());

    const auto plain = [](const Json& j) { return nlohmann::json::parse(j.dump()); };
    const auto v1 = nlohmann::json::parse(plynth::test::readTextFile(dataFile("settings-v1.json")));
    REQUIRE(plynth::test::schemaProblem("settings.v1.schema.json", v1).empty());
    REQUIRE_FALSE(plynth::test::schemaProblem("settings.schema.json", v1).empty());

    const fs::path file = tmp.path() / "settings.json";
    plynth::test::requireOk(saveSettings(l.settings, file));
    const std::string text = plynth::test::readTextFile(file);
    REQUIRE(text.find("\"version\": " + std::to_string(kSettingsFormatVersion)) != std::string::npos);
    REQUIRE(text.find("\"recent_projects\": []") != std::string::npos);
    REQUIRE(plynth::test::schemaProblem("settings.schema.json", plain(settingsToJson(l.settings))).empty());

    const SettingsLoad bad = [&] {
        std::ofstream(file, std::ios::binary) << R"({"format":"plynth-settings","version":1,"recent_projects":[]})";
        return loadSettings(file);
    }();
    REQUIRE(bad.status.code == ErrorCode::BadFile);
}

TEST_CASE("recent projects are listed newest first without repeats", "[core][settings][recent]") {
    MachineSettings s;
    const SessionTime t0 = sessionNow();
    addRecentProject(s, "D:/Projects/A", "A", t0);
    addRecentProject(s, "D:/Projects/B", "B", t0 + std::chrono::seconds(10));
    REQUIRE(s.recentProjects.size() == 2);
    REQUIRE(s.recentProjects[0].name == "B");

    addRecentProject(s, "d:/projects/a/", "A renamed", t0 + std::chrono::seconds(20));
    REQUIRE(s.recentProjects.size() == 2);
    REQUIRE(s.recentProjects[0].name == "A renamed");
    REQUIRE(s.recentProjects[0].lastOpened == t0 + std::chrono::seconds(20));
    REQUIRE(s.recentProjects[1].name == "B");

    REQUIRE_FALSE(removeRecentProject(s, "D:/Projects/Z"));
    REQUIRE(removeRecentProject(s, "D:/PROJECTS/B"));
    REQUIRE(s.recentProjects.size() == 1);
}

TEST_CASE("the recent list is capped at 30", "[core][settings][recent]") {
    MachineSettings s;
    const SessionTime t0 = sessionNow();
    for (int i = 0; i < 35; ++i) {
        addRecentProject(s, "D:/Projects/P" + std::to_string(i), "P" + std::to_string(i), t0 + std::chrono::seconds(i));
    }
    REQUIRE(s.recentProjects.size() == kMaxRecentProjects);
    REQUIRE(s.recentProjects.front().name == "P34");
    REQUIRE(s.recentProjects.back().name == "P5");
}

TEST_CASE("prune takes off only entries whose folder is gone", "[core][settings][recent]") {
    plynth::test::TempDir tmp("settings-prune");
    fs::create_directories(tmp.path() / "here");
    MachineSettings s;
    addRecentProject(s, tmp.path() / "gone", "Gone", sessionNow());
    addRecentProject(s, tmp.path() / "here", "Here", sessionNow());
    REQUIRE(s.recentProjects.size() == 2);
    REQUIRE(pruneRecentProjects(s) == 1);
    REQUIRE(s.recentProjects.size() == 1);
    REQUIRE(s.recentProjects[0].name == "Here");
    REQUIRE(pruneRecentProjects(s) == 0);
}

TEST_CASE("recent projects round trip and validate", "[core][settings][recent][schema]") {
    plynth::test::TempDir tmp("settings-recent");
    MachineSettings s;
    addRecentProject(s, "D:/Projects/Flat ü", "Flat ü", sessionNow());
    addRecentProject(s, "D:/Projects/House", "House", sessionNow());
    const fs::path file = tmp.path() / "settings.json";
    plynth::test::requireOk(saveSettings(s, file));
    const SettingsLoad loaded = loadSettings(file);
    plynth::test::requireOk(loaded.status);
    REQUIRE(loaded.settings == s);
    const auto json = nlohmann::json::parse(settingsToJson(s).dump());
    REQUIRE(plynth::test::schemaProblem("settings.schema.json", json).empty());

    const auto bad = [&](const std::string& entry) {
        std::ofstream(file, std::ios::binary) << R"({"format":"plynth-settings","version":2,"recent_projects":[)" + entry + "]}";
        return loadSettings(file).status;
    };
    REQUIRE(bad(R"({"path":"","name":"A","last_opened":"2026-01-01T00:00:00Z"})").where == "/recent_projects/0/path");
    REQUIRE(bad(R"({"path":"D:/A","name":5,"last_opened":"2026-01-01T00:00:00Z"})").where == "/recent_projects/0/name");
    REQUIRE(bad(R"({"path":"D:/A","name":"A","last_opened":"yesterday"})").where == "/recent_projects/0/last_opened");
    REQUIRE(bad(R"({"path":"D:/A","name":"A","last_opened":"2026-01-01T00:00:00Z","x":1})").where == "/recent_projects/0/x");
}

TEST_CASE("the thumbnail path is stable, per folder and under the settings folder", "[core][settings][recent]") {
    plynth::test::TempDir tmp("settings-thumb");
    plynth::test::ScopedEnv env("PLYNTH_CONFIG_DIR", plynth::pathToUtf8(tmp.path() / "config"));
    const fs::path a = recentThumbnailPath("D:/Projects/Flat");
    REQUIRE(a == recentThumbnailPath("d:/projects/flat/"));
    REQUIRE(a != recentThumbnailPath("D:/Projects/House"));
    REQUIRE(a.parent_path() == tmp.path() / "config" / "thumbnails");
    REQUIRE(a.extension() == ".png");
    REQUIRE(a.stem().string().size() == 16);
}

TEST_CASE("PLYNTH_CONFIG_DIR changes the settings file", "[core][settings]") {
    // The variable is set in the ANSI code page, so this folder name stays plain ASCII.
    const fs::path base = fs::temp_directory_path() / ("plynth-settings-env-" + std::to_string(_getpid()));
    std::error_code ignore;
    fs::remove_all(base, ignore);
    struct Cleanup {
        fs::path path;
        ~Cleanup() { std::error_code e; fs::remove_all(path, e); }
    } cleanup{base};
    {
        plynth::test::ScopedEnv env("PLYNTH_CONFIG_DIR", pathToUtf8(base / "cfg"));
        REQUIRE(settingsFolder() == base / "cfg");
        REQUIRE(settingsFile() == base / "cfg" / "settings.json");
        MachineSettings s;
        s.keepImportedZips = true;
        plynth::test::requireOk(saveSettings(s));
        REQUIRE(fs::exists(base / "cfg" / "settings.json"));
        REQUIRE(loadSettings().settings.keepImportedZips);
    }
    REQUIRE(settingsFolder() != base / "cfg");
}

TEST_CASE("without PLYNTH_CONFIG_DIR the folder is Plynth under the user's AppData", "[core][settings]") {
    plynth::test::ScopedEnv env("PLYNTH_CONFIG_DIR", "");
    const fs::path folder = settingsFolder();
    INFO(pathToUtf8(folder));
    const fs::path roaming = roamingAppData();
    REQUIRE_FALSE(roaming.empty());
    // The test program points APPDATA at a scratch folder, so the name AppData need not be in the path.
    REQUIRE(folder == roaming / "Plynth");
}

TEST_CASE("default folders sit under Documents\\Plynth", "[core][settings]") {
    const fs::path library = defaultLibraryFolder();
    const fs::path projects = defaultProjectsFolder();
    REQUIRE(library.filename() == "Library");
    REQUIRE(projects.filename() == "Projects");
    REQUIRE(library.parent_path() == projects.parent_path());
    REQUIRE(library.parent_path().filename() == "Plynth");
}

TEST_CASE("a version 2 settings file with an engine is read and saved as the current version", "[core][settings][migrate]") {
    plynth::test::TempDir tmp("settings-v2");
    const SettingsLoad l = loadSettings(dataFile("settings-v2.json"));
    plynth::test::requireOk(l.status);
    REQUIRE(l.settings.library == fs::path("D:/Lib"));
    REQUIRE(l.settings.keepImportedZips);
    REQUIRE(l.settings.triangleWarning == 1000);
    REQUIRE(l.settings.recentProjects.size() == 1);

    const auto v2 = nlohmann::json::parse(plynth::test::readTextFile(dataFile("settings-v2.json")));
    REQUIRE(plynth::test::schemaProblem("settings.v2.schema.json", v2).empty());
    REQUIRE_FALSE(plynth::test::schemaProblem("settings.schema.json", v2).empty());

    const fs::path file = tmp.path() / "settings.json";
    plynth::test::requireOk(saveSettings(l.settings, file));
    const std::string text = plynth::test::readTextFile(file);
    REQUIRE(text.find("\"version\": " + std::to_string(kSettingsFormatVersion)) != std::string::npos);
    REQUIRE(text.find("thumbnail_engine") == std::string::npos);
    const auto saved = nlohmann::json::parse(text);
    REQUIRE(plynth::test::schemaProblem("settings.schema.json", saved).empty());
}

TEST_CASE("a version 4 file with tour_done is read and the flag is dropped", "[core][settings][migrate]") {
    MachineSettings v4;
    REQUIRE(settingsFromJson(Json::parse(R"({"format": "plynth-settings", "version": 4, "tour_done": true})"), v4).ok());
    CHECK(v4 == MachineSettings{});
    const auto old = nlohmann::json::parse(R"({"format": "plynth-settings", "version": 4, "tour_done": false})");
    CHECK(plynth::test::schemaProblem("settings.v4.schema.json", old).empty());
    CHECK_FALSE(plynth::test::schemaProblem("settings.schema.json", old).empty());
    const Json written = settingsToJson(v4);
    CHECK_FALSE(written.contains("tour_done"));
    CHECK(written.at("version") == kSettingsFormatVersion);
}

TEST_CASE("tour_done is refused outside version 4 and must be true or false there", "[core][settings]") {
    MachineSettings s;
    for (const char* text : {R"({"format": "plynth-settings", "version": 3, "tour_done": true})",
                             R"({"format": "plynth-settings", "version": 5, "tour_done": true})"}) {
        INFO(text);
        const Status refused = settingsFromJson(Json::parse(text), s);
        CHECK(refused.code == ErrorCode::BadFile);
        CHECK(refused.where == "/tour_done");
    }
    const Status bad = settingsFromJson(Json::parse(R"({"format": "plynth-settings", "version": 4, "tour_done": "yes"})"), s);
    CHECK(bad.code == ErrorCode::BadFile);
    CHECK(bad.where == "/tour_done");
}

TEST_CASE("the side panel and the window places survive a save and a load", "[core][settings]") {
    CHECK(MachineSettings{}.sidePanelOpen);
    CHECK(MachineSettings{}.sidePanelWidth == 0);
    CHECK(MachineSettings{}.windows.empty());
    plynth::test::TempDir tmp("settings-windows");
    MachineSettings s;
    s.sidePanelOpen = false;
    s.sidePanelWidth = 420;
    s.windows["assets"] = WindowPlace{-1500, 40, 800, 600, "Screen two", false};
    s.windows["material-import"] = WindowPlace{10, 20, 1000, 700, "", true};
    const fs::path file = tmp.path() / "settings.json";
    plynth::test::requireOk(saveSettings(s, file));
    const SettingsLoad l = loadSettings(file);
    plynth::test::requireOk(l.status);
    CHECK(l.settings == s);
    const auto plain = [](const Json& j) { return nlohmann::json::parse(j.dump()); };
    CHECK(plynth::test::schemaProblem("settings.schema.json", plain(settingsToJson(s))).empty());
}

TEST_CASE("the side panel and the window places are refused in older files and checked", "[core][settings]") {
    MachineSettings s;
    const auto where = [&](const char* text) { return settingsFromJson(Json::parse(text), s).where; };
    CHECK(where(R"({"format": "plynth-settings", "version": 4, "side_panel": {"open": true}})") == "/side_panel");
    CHECK(where(R"({"format": "plynth-settings", "version": 4, "windows": {}})") == "/windows");
    CHECK(where(R"({"format": "plynth-settings", "version": 5, "side_panel": []})") == "/side_panel");
    CHECK(where(R"({"format": "plynth-settings", "version": 5, "side_panel": {"open": 1}})") == "/side_panel/open");
    CHECK(where(R"({"format": "plynth-settings", "version": 5, "side_panel": {"width": -1}})") == "/side_panel/width");
    CHECK(where(R"({"format": "plynth-settings", "version": 5, "side_panel": {"colour": 1}})") == "/side_panel/colour");
    CHECK(where(R"({"format": "plynth-settings", "version": 5, "windows": {"Assets": {"x": 0, "y": 0, "width": 1, "height": 1}}})") ==
          "/windows/Assets");
    CHECK(where(R"({"format": "plynth-settings", "version": 5, "windows": {"assets": {"x": 0, "y": 0, "width": 0, "height": 1}}})") ==
          "/windows/assets/width");
    CHECK(where(R"({"format": "plynth-settings", "version": 5, "windows": {"assets": {"y": 0, "width": 5, "height": 1}}})") ==
          "/windows/assets/x");
    CHECK(where(R"({"format": "plynth-settings", "version": 5, "windows": {"assets": {"x": 0, "y": 0, "width": 5, "height": 1, "screen": 2}}})") ==
          "/windows/assets/screen");
    CHECK(where(R"({"format": "plynth-settings", "version": 5, "windows": {"assets": {"x": 0, "y": 0, "width": 5, "height": 1, "z": 2}}})") ==
          "/windows/assets/z");
    CHECK(where(R"({"format": "plynth-settings", "version": 5, "windows": {"assets": 3}})") == "/windows/assets");
}

TEST_CASE("a version 6 settings file reads the panel defaults and is written as the current version", "[core][settings][migrate]") {
    plynth::test::TempDir tmp("settings-v6");
    const SettingsLoad l = loadSettings(dataFile("settings-v6.json"));
    plynth::test::requireOk(l.status);
    CHECK_FALSE(l.settings.sidePanelOpen);
    CHECK(l.settings.sidePanelWidth == 340);
    CHECK(l.settings.sidePanelTab == "selection");
    CHECK_FALSE(l.settings.bottomPanelOpen);
    CHECK(l.settings.bottomPanelHeight == 0);
    CHECK(l.settings.bottomPanelTab == "problems");
    CHECK(l.settings.interfaceScale == 100);
    CHECK(l.settings.autosaveSeconds == 30);
    CHECK_FALSE(l.settings.railPinned);
    CHECK(l.settings.sectionFolds.empty());
    CHECK_FALSE(l.settings.exportInOwnWindow);

    const auto v6 = nlohmann::json::parse(plynth::test::readTextFile(dataFile("settings-v6.json")));
    CHECK(plynth::test::schemaProblem("settings.v6.schema.json", v6).empty());
    CHECK_FALSE(plynth::test::schemaProblem("settings.schema.json", v6).empty());

    const fs::path file = tmp.path() / "settings.json";
    plynth::test::requireOk(saveSettings(l.settings, file));
    const auto saved = nlohmann::json::parse(plynth::test::readTextFile(file));
    CHECK(saved.at("version") == 9);
    CHECK(saved.at("interface_scale") == 100);
    CHECK(saved.at("autosave_seconds") == 30);
    CHECK(saved.at("side_panel").at("tab") == "selection");
    CHECK(saved.at("bottom_panel").at("open") == false);
    CHECK(saved.at("bottom_panel").at("height") == 0);
    CHECK(saved.at("bottom_panel").at("tab") == "problems");
    CHECK(saved.at("rail").at("pinned") == false);
    CHECK(saved.at("side_panel").at("folds").empty());
    CHECK(saved.at("export_page").at("own_window") == false);
    CHECK(plynth::test::schemaProblem("settings.schema.json", saved).empty());
}

TEST_CASE("every inspector and bottom panel tab and the rail pin survive a save and a load", "[core][settings]") {
    plynth::test::TempDir tmp("settings-panels");
    const fs::path file = tmp.path() / "settings.json";
    const auto plain = [](const Json& j) { return nlohmann::json::parse(j.dump()); };
    for (std::size_t i = 0; i < kInspectorTabs.size(); ++i) {
        MachineSettings s;
        s.sidePanelTab = std::string(kInspectorTabs[i]);
        s.bottomPanelTab = std::string(kBottomPanelTabs[i % kBottomPanelTabs.size()]);
        s.bottomPanelOpen = i % 2 == 0;
        s.bottomPanelHeight = 120 + static_cast<int>(i) * 50;
        s.railPinned = i % 2 == 1;
        s.exportInOwnWindow = i % 2 == 0;
        s.sectionFolds["Section " + std::to_string(i)] = i % 2 == 1;
        INFO(s.sidePanelTab << " " << s.bottomPanelTab);
        plynth::test::requireOk(saveSettings(s, file));
        const SettingsLoad l = loadSettings(file);
        plynth::test::requireOk(l.status);
        CHECK(l.settings == s);
        CHECK(plynth::test::schemaProblem("settings.schema.json", plain(settingsToJson(s))).empty());
    }
}

TEST_CASE("bad panel tabs, heights and rail values are refused with their pointer", "[core][settings]") {
    MachineSettings s;
    const auto where = [&](const char* text) { return settingsFromJson(Json::parse(text), s).where; };
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "side_panel": {"tab": "assets"}})") == "/side_panel/tab");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "side_panel": {"tab": 1}})") == "/side_panel/tab");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "bottom_panel": {"tab": "log"}})") == "/bottom_panel/tab");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "bottom_panel": {"height": -1}})") == "/bottom_panel/height");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "bottom_panel": {"height": 10001}})") == "/bottom_panel/height");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "bottom_panel": {"open": "yes"}})") == "/bottom_panel/open");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "bottom_panel": {"colour": 1}})") == "/bottom_panel/colour");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "bottom_panel": []})") == "/bottom_panel");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "rail": {"pinned": 1}})") == "/rail/pinned");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "rail": {"width": 1}})") == "/rail/width");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "rail": true})") == "/rail");
    CHECK(where(R"({"format": "plynth-settings", "version": 6, "bottom_panel": {"open": true}})") == "/bottom_panel");
    CHECK(where(R"({"format": "plynth-settings", "version": 6, "rail": {"pinned": true}})") == "/rail");
    CHECK(where(R"({"format": "plynth-settings", "version": 6, "side_panel": {"tab": "floor"}})") == "/side_panel/tab");
    CHECK(where(R"({"format": "plynth-settings", "version": 6, "side_panel": {"folds": {}}})") == "/side_panel/folds");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "side_panel": {"folds": []}})") == "/side_panel/folds");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "side_panel": {"folds": {"Asset": 1}}})") ==
          "/side_panel/folds/Asset");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "side_panel": {"folds": {"": true}}})") == "/side_panel/folds/");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "export_page": {"own_window": "yes"}})") ==
          "/export_page/own_window");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "export_page": {"width": 1}})") == "/export_page/width");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "export_page": true})") == "/export_page");
    CHECK(where(R"({"format": "plynth-settings", "version": 6, "export_page": {"own_window": true}})") == "/export_page");

    const auto badTab = nlohmann::json::parse(R"({"format": "plynth-settings", "version": 9, "side_panel": {"tab": "assets"}})");
    CHECK_FALSE(plynth::test::schemaProblem("settings.schema.json", badTab).empty());
    const auto badHeight = nlohmann::json::parse(R"({"format": "plynth-settings", "version": 9, "bottom_panel": {"height": 20000}})");
    CHECK_FALSE(plynth::test::schemaProblem("settings.schema.json", badHeight).empty());
    const auto badFold = nlohmann::json::parse(R"({"format": "plynth-settings", "version": 9, "side_panel": {"folds": {"Asset": 1}}})");
    CHECK_FALSE(plynth::test::schemaProblem("settings.schema.json", badFold).empty());
}

TEST_CASE("a version 7 settings file keeps its side tab, reads a terminal bottom tab as problems and is written as version 9",
          "[core][settings][migrate]") {
    plynth::test::TempDir tmp("settings-v7");
    const SettingsLoad l = loadSettings(dataFile("settings-v7.json"));
    plynth::test::requireOk(l.status);
    CHECK(l.settings.sidePanelTab == "project");
    CHECK(l.settings.bottomPanelTab == "problems");
    CHECK(l.settings.bottomPanelOpen);
    CHECK(l.settings.bottomPanelHeight == 300);
    CHECK(l.settings.interfaceScale == 100);
    CHECK(l.settings.autosaveSeconds == kDefaultAutosaveSeconds);
    CHECK(l.settings.railPinned);

    const auto v7 = nlohmann::json::parse(plynth::test::readTextFile(dataFile("settings-v7.json")));
    CHECK(plynth::test::schemaProblem("settings.v7.schema.json", v7).empty());
    CHECK_FALSE(plynth::test::schemaProblem("settings.schema.json", v7).empty());

    const fs::path file = tmp.path() / "settings.json";
    plynth::test::requireOk(saveSettings(l.settings, file));
    const auto saved = nlohmann::json::parse(plynth::test::readTextFile(file));
    CHECK(saved.at("version") == 9);
    CHECK(saved.at("bottom_panel").at("tab") == "problems");
    CHECK(saved.at("side_panel").at("tab") == "project");
    CHECK(saved.at("interface_scale") == 100);
    CHECK(saved.at("autosave_seconds") == 30);
    CHECK(plynth::test::schemaProblem("settings.schema.json", saved).empty());
}

TEST_CASE("the terminal side tab, the interface scale and the autosave interval survive a save and a load",
          "[core][settings]") {
    plynth::test::TempDir tmp("settings-v8");
    const fs::path file = tmp.path() / "settings.json";
    for (const int scale : kInterfaceScales) {
        MachineSettings s;
        s.sidePanelTab = "terminal";
        s.interfaceScale = scale;
        s.autosaveSeconds = scale == 100 ? kMinAutosaveSeconds : kMaxAutosaveSeconds;
        plynth::test::requireOk(saveSettings(s, file));
        const SettingsLoad l = loadSettings(file);
        plynth::test::requireOk(l.status);
        CHECK(l.settings == s);
        CHECK(plynth::test::schemaProblem("settings.schema.json", nlohmann::json::parse(settingsToJson(s).dump())).empty());
    }
}

TEST_CASE("a bad interface scale or autosave interval is refused with its pointer", "[core][settings]") {
    MachineSettings s;
    const auto where = [&](const char* text) { return settingsFromJson(Json::parse(text), s).where; };
    CHECK(where(R"({"format": "plynth-settings", "version": 8, "interface_scale": 110})") == "/interface_scale");
    CHECK(where(R"({"format": "plynth-settings", "version": 8, "interface_scale": "125"})") == "/interface_scale");
    CHECK(where(R"({"format": "plynth-settings", "version": 8, "autosave_seconds": 9})") == "/autosave_seconds");
    CHECK(where(R"({"format": "plynth-settings", "version": 8, "autosave_seconds": 601})") == "/autosave_seconds");
    CHECK(where(R"({"format": "plynth-settings", "version": 8, "autosave_seconds": 30.5})") == "/autosave_seconds");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "interface_scale": 125})") == "/interface_scale");
    CHECK(where(R"({"format": "plynth-settings", "version": 7, "autosave_seconds": 30})") == "/autosave_seconds");
    CHECK(where(R"({"format": "plynth-settings", "version": 8, "bottom_panel": {"tab": "terminal"}})") == "/bottom_panel/tab");

    const auto badScale = nlohmann::json::parse(R"({"format": "plynth-settings", "version": 9, "interface_scale": 110})");
    CHECK_FALSE(plynth::test::schemaProblem("settings.schema.json", badScale).empty());
    const auto badSave = nlohmann::json::parse(R"({"format": "plynth-settings", "version": 9, "autosave_seconds": 5})");
    CHECK_FALSE(plynth::test::schemaProblem("settings.schema.json", badSave).empty());
}

TEST_CASE("a version 8 settings file reads as the native engine and is written as version 9", "[core][settings][migrate]") {
    plynth::test::TempDir tmp("settings-v8-engine");
    const SettingsLoad l = loadSettings(dataFile("settings-v8.json"));
    plynth::test::requireOk(l.status);
    CHECK(l.settings.buildEngine == BuildEngine::Native);
    CHECK(l.settings.interfaceScale == 125);
    CHECK(l.settings.autosaveSeconds == 60);

    const auto v8 = nlohmann::json::parse(plynth::test::readTextFile(dataFile("settings-v8.json")));
    CHECK(plynth::test::schemaProblem("settings.v8.schema.json", v8).empty());
    CHECK_FALSE(plynth::test::schemaProblem("settings.schema.json", v8).empty());

    const fs::path file = tmp.path() / "settings.json";
    plynth::test::requireOk(saveSettings(l.settings, file));
    const auto saved = nlohmann::json::parse(plynth::test::readTextFile(file));
    CHECK(saved.at("version") == 9);
    CHECK(saved.at("build_engine") == "native");
    CHECK(plynth::test::schemaProblem("settings.schema.json", saved).empty());
}

TEST_CASE("the build engine setting survives a save and a load and refuses bad values", "[core][settings]") {
    plynth::test::TempDir tmp("settings-engine");
    const fs::path file = tmp.path() / "settings.json";
    MachineSettings s;
    s.buildEngine = BuildEngine::Blender;
    plynth::test::requireOk(saveSettings(s, file));
    const SettingsLoad l = loadSettings(file);
    plynth::test::requireOk(l.status);
    CHECK(l.settings.buildEngine == BuildEngine::Blender);
    CHECK(l.settings == s);

    MachineSettings out;
    const auto where = [&](const char* text) { return settingsFromJson(Json::parse(text), out).where; };
    CHECK(where(R"({"format": "plynth-settings", "version": 9, "build_engine": "cycles"})") == "/build_engine");
    CHECK(where(R"({"format": "plynth-settings", "version": 9, "build_engine": 3})") == "/build_engine");
    CHECK(where(R"({"format": "plynth-settings", "version": 8, "build_engine": "native"})") == "/build_engine");
    const auto bad = nlohmann::json::parse(R"({"format": "plynth-settings", "version": 9, "build_engine": "cycles"})");
    CHECK_FALSE(plynth::test::schemaProblem("settings.schema.json", bad).empty());
}

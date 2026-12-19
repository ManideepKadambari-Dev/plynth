#include "plynth/core/Settings.h"

#include "FileIo.h"

#include "plynth/core/OpenInBlender.h"
#include "plynth/core/ProjectFiles.h"

#include <nlohmann/json.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>
#include <system_error>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// The value of an environment variable as a path. Empty when it is not set or empty.
fs::path pathFromEnvironment(const wchar_t* name)
{
    const DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
    if (size == 0) return {};
    std::wstring value(size, L'\0');
    const DWORD got = GetEnvironmentVariableW(name, value.data(), size);
    value.resize(got);
    return fs::path(value);
}

// A Windows known folder such as Documents. Empty when Windows does not know it.
fs::path knownFolder(const KNOWNFOLDERID& id)
{
    PWSTR raw = nullptr;
    fs::path result;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &raw)) && raw) result = fs::path(raw);
    CoTaskMemFree(raw);
    return result;
}

// Reads a path field that may be null. False and a status when it is not a non empty string.
bool readOptionalPath(const Json& json, const char* key, std::optional<fs::path>& out, Status& status)
{
    const auto it = json.find(key);
    if (it == json.end() || it->is_null()) {
        out.reset();
        return true;
    }
    if (!it->is_string() || it->get<std::string>().empty()) {
        status = fail(ErrorCode::BadFile, std::string("\"") + key + "\" must be a path or null.", std::string("/") + key);
        return false;
    }
    out = pathFromUtf8(it->get<std::string>());
    return true;
}

// The key that says two paths name the same project folder: absolute, tidy, no trailing separator, lower case.
std::string folderKey(const fs::path& folder)
{
    std::error_code ec;
    fs::path result = fs::absolute(folder, ec);
    if (ec) result = folder;
    result = result.lexically_normal();
    if (!result.has_filename() && result.has_parent_path() && result != result.root_path()) result = result.parent_path();
    std::string text = pathToUtf8(result);
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

// Reads a whole number field of an object that must lie in a range. False and a status when it does not.
bool readInt(const Json& object, const char* key, int low, int high, const std::string& at, int& out, Status& status)
{
    const auto it = object.find(key);
    if (it == object.end() || !it->is_number_integer() || it->get<long long>() < low || it->get<long long>() > high) {
        status = fail(ErrorCode::BadFile,
                      std::string("\"") + key + "\" must be a whole number from " + std::to_string(low) + " to " +
                          std::to_string(high) + ".",
                      at + "/" + key);
        return false;
    }
    out = static_cast<int>(it->get<long long>());
    return true;
}

// Reads a field that must be true or false into out. False and a status when it is something else.
bool readBool(const Json& object, const char* key, const std::string& at, bool& out, Status& status)
{
    const auto it = object.find(key);
    if (it == object.end()) return true;
    if (!it->is_boolean()) {
        status = fail(ErrorCode::BadFile, std::string("\"") + key + "\" must be true or false.", at + "/" + key);
        return false;
    }
    out = it->get<bool>();
    return true;
}

// Reads a tab name that must be one of the names given. False and a status when it is not.
template <std::size_t N>
bool readTab(const Json& object, const std::array<std::string_view, N>& names, const std::string& at, std::string& out,
             Status& status)
{
    const auto it = object.find("tab");
    if (it == object.end()) return true;
    const bool known = it->is_string() &&
                       std::find(names.begin(), names.end(), std::string_view(it->get_ref<const std::string&>())) != names.end();
    if (!known) {
        std::string list;
        for (const std::string_view name : names) list += (list.empty() ? "\"" : ", \"") + std::string(name) + "\"";
        status = fail(ErrorCode::BadFile, "\"tab\" must be one of " + list + ".", at + "/tab");
        return false;
    }
    out = it->get<std::string>();
    return true;
}

// Checks that an object holds only the given fields. False and a status naming the first unknown one.
bool onlyFields(const Json& object, const std::set<std::string>& fields, const std::string& at, Status& status)
{
    for (const auto& [key, value] : object.items()) {
        if (!fields.count(key)) {
            status = fail(ErrorCode::BadFile, "Unknown field \"" + key + "\".", at + "/" + key);
            return false;
        }
    }
    return true;
}

// Reads "folds" of "side_panel": the fold of each inspector section the user changed, by title.
bool readSectionFolds(const Json& panel, MachineSettings& out, Status& status)
{
    const auto it = panel.find("folds");
    if (it == panel.end()) return true;
    if (!it->is_object() || it->size() > kMaxSectionFolds) {
        status = fail(ErrorCode::BadFile, "\"folds\" must be an object with at most 64 sections.", "/side_panel/folds");
        return false;
    }
    for (const auto& [title, folded] : it->items()) {
        const std::string at = "/side_panel/folds/" + title;
        if (title.empty() || title.size() > kMaxSectionTitleLength) {
            status = fail(ErrorCode::BadFile, "A section title must be 1 to 64 characters.", at);
            return false;
        }
        if (!folded.is_boolean()) {
            status = fail(ErrorCode::BadFile, "A section fold must be true or false.", at);
            return false;
        }
        out.sectionFolds[title] = folded.get<bool>();
    }
    return true;
}

// Reads "side_panel": whether the inspector is open, its width, its tab and its section folds. Missing means open
// at the theme width on the Selection tab with every section in its own default fold. "tab" and "folds" came with
// version 7.
bool readSidePanel(const Json& json, long long fileVersion, MachineSettings& out, Status& status)
{
    const auto it = json.find("side_panel");
    if (it == json.end()) return true;
    if (!it->is_object()) {
        status = fail(ErrorCode::BadFile, "\"side_panel\" must be an object.", "/side_panel");
        return false;
    }
    const std::set<std::string> fields = fileVersion >= 7 ? std::set<std::string>{"open", "width", "tab", "folds"}
                                                          : std::set<std::string>{"open", "width"};
    if (!onlyFields(*it, fields, "/side_panel", status)) return false;
    if (!readBool(*it, "open", "/side_panel", out.sidePanelOpen, status)) return false;
    if (it->contains("width") && !readInt(*it, "width", 0, 10000, "/side_panel", out.sidePanelWidth, status)) return false;
    if (!readTab(*it, kInspectorTabs, "/side_panel", out.sidePanelTab, status)) return false;
    return readSectionFolds(*it, out, status);
}

// Reads "bottom_panel": whether the panel under the plan is open, its height and its tab. Missing means closed at
// the theme height on the Problems tab. A file older than version 8 may name the Terminal tab, which moved to the
// side panel; it reads as Problems.
bool readBottomPanel(const Json& json, long long fileVersion, MachineSettings& out, Status& status)
{
    const auto it = json.find("bottom_panel");
    if (it == json.end()) return true;
    if (!it->is_object()) {
        status = fail(ErrorCode::BadFile, "\"bottom_panel\" must be an object.", "/bottom_panel");
        return false;
    }
    if (!onlyFields(*it, {"open", "height", "tab"}, "/bottom_panel", status)) return false;
    if (!readBool(*it, "open", "/bottom_panel", out.bottomPanelOpen, status)) return false;
    if (it->contains("height") && !readInt(*it, "height", 0, 10000, "/bottom_panel", out.bottomPanelHeight, status)) {
        return false;
    }
    if (fileVersion < 8) {
        const auto tab = it->find("tab");
        if (tab != it->end() && tab->is_string() && tab->get<std::string>() == "terminal") {
            out.bottomPanelTab = "problems";
            return true;
        }
    }
    return readTab(*it, kBottomPanelTabs, "/bottom_panel", out.bottomPanelTab, status);
}

// Reads "interface_scale" and "autosave_seconds" (version 8). Missing means 100 percent and every 30 seconds.
bool readInterfaceFields(const Json& json, MachineSettings& out, Status& status)
{
    if (const auto it = json.find("interface_scale"); it != json.end()) {
        const bool valid = it->is_number_integer() &&
                           std::find(kInterfaceScales.begin(), kInterfaceScales.end(), it->get<long long>()) !=
                               kInterfaceScales.end();
        if (!valid) {
            status = fail(ErrorCode::BadFile, "\"interface_scale\" must be 100, 125 or 150.", "/interface_scale");
            return false;
        }
        out.interfaceScale = static_cast<int>(it->get<long long>());
    }
    if (json.contains("autosave_seconds") &&
        !readInt(json, "autosave_seconds", kMinAutosaveSeconds, kMaxAutosaveSeconds, "", out.autosaveSeconds, status)) {
        return false;
    }
    return true;
}

// Reads "build_engine" (version 9). Missing means the default engine, native.
bool readBuildEngine(const Json& json, MachineSettings& out, Status& status)
{
    const auto it = json.find("build_engine");
    if (it == json.end()) return true;
    const std::optional<BuildEngine> engine = it->is_string() ? buildEngineFromName(it->get<std::string>()) : std::nullopt;
    if (!engine) {
        status = fail(ErrorCode::BadFile, "\"build_engine\" must be \"blender\" or \"native\".", "/build_engine");
        return false;
    }
    out.buildEngine = *engine;
    return true;
}

// Reads "rail": whether the tool rail is pinned open. Missing means not pinned.
bool readRail(const Json& json, MachineSettings& out, Status& status)
{
    const auto it = json.find("rail");
    if (it == json.end()) return true;
    if (!it->is_object()) {
        status = fail(ErrorCode::BadFile, "\"rail\" must be an object.", "/rail");
        return false;
    }
    if (!onlyFields(*it, {"pinned"}, "/rail", status)) return false;
    return readBool(*it, "pinned", "/rail", out.railPinned, status);
}

// Reads "export_page": whether the Export step opens in a window of its own. Missing means on the main window.
bool readExportPage(const Json& json, MachineSettings& out, Status& status)
{
    const auto it = json.find("export_page");
    if (it == json.end()) return true;
    if (!it->is_object()) {
        status = fail(ErrorCode::BadFile, "\"export_page\" must be an object.", "/export_page");
        return false;
    }
    if (!onlyFields(*it, {"own_window"}, "/export_page", status)) return false;
    return readBool(*it, "own_window", "/export_page", out.exportInOwnWindow, status);
}

// Says whether a window name is 1 to 32 lower case letters, digits and dashes.
bool validWindowName(const std::string& name)
{
    if (name.empty() || name.size() > kMaxWindowNameLength) return false;
    return std::all_of(name.begin(), name.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; });
}

// Reads "windows": the last place of each of the app's own windows.
bool readWindowPlaces(const Json& json, MachineSettings& out, Status& status)
{
    const auto it = json.find("windows");
    if (it == json.end()) return true;
    if (!it->is_object() || it->size() > kMaxWindowPlaces) {
        status = fail(ErrorCode::BadFile, "\"windows\" must be an object with at most 16 windows.", "/windows");
        return false;
    }
    static const std::set<std::string> fields{"x", "y", "width", "height", "screen", "maximized"};
    for (const auto& [name, entry] : it->items()) {
        const std::string at = "/windows/" + name;
        if (!validWindowName(name)) {
            status = fail(ErrorCode::BadFile, "A window name must be lower case letters, digits and dashes.", at);
            return false;
        }
        if (!entry.is_object()) {
            status = fail(ErrorCode::BadFile, "A window place must be an object.", at);
            return false;
        }
        for (const auto& [key, value] : entry.items()) {
            if (!fields.count(key)) {
                status = fail(ErrorCode::BadFile, "Unknown field \"" + key + "\".", at + "/" + key);
                return false;
            }
        }
        WindowPlace place;
        if (!readInt(entry, "x", -100000, 100000, at, place.x, status)) return false;
        if (!readInt(entry, "y", -100000, 100000, at, place.y, status)) return false;
        if (!readInt(entry, "width", 1, 100000, at, place.width, status)) return false;
        if (!readInt(entry, "height", 1, 100000, at, place.height, status)) return false;
        if (const auto screen = entry.find("screen"); screen != entry.end()) {
            if (!screen->is_string()) {
                status = fail(ErrorCode::BadFile, "\"screen\" must be text.", at + "/screen");
                return false;
            }
            place.screen = screen->get<std::string>();
        }
        if (const auto maximized = entry.find("maximized"); maximized != entry.end()) {
            if (!maximized->is_boolean()) {
                status = fail(ErrorCode::BadFile, "\"maximized\" must be true or false.", at + "/maximized");
                return false;
            }
            place.maximized = maximized->get<bool>();
        }
        out.windows[name] = place;
    }
    return true;
}

// Reads the whole text of a file. False when it cannot be opened.
bool readText(const fs::path& file, std::string& out)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    out = buffer.str();
    return true;
}

}

// The folder that holds settings.json.
fs::path settingsFolder()
{
    if (fs::path dir = pathFromEnvironment(L"PLYNTH_CONFIG_DIR"); !dir.empty()) return dir;
    fs::path roaming = knownFolder(FOLDERID_RoamingAppData);
    if (roaming.empty()) roaming = pathFromEnvironment(L"APPDATA");
    return roaming / "Plynth";
}

// The settings file.
fs::path settingsFile()
{
    return settingsFolder() / pathFromUtf8(kSettingsFileName);
}

// Documents\Plynth\Library.
fs::path defaultLibraryFolder()
{
    fs::path docs = knownFolder(FOLDERID_Documents);
    if (docs.empty()) docs = pathFromEnvironment(L"USERPROFILE") / "Documents";
    return docs / "Plynth" / "Library";
}

// Documents\Plynth\Projects.
fs::path defaultProjectsFolder()
{
    return defaultLibraryFolder().parent_path() / "Projects";
}

// Puts a project at the top of the recent list.
void addRecentProject(MachineSettings& settings, const fs::path& folder, const std::string& name, SessionTime when)
{
    const std::string key = folderKey(folder);
    std::erase_if(settings.recentProjects, [&](const RecentProject& r) { return folderKey(r.path) == key; });
    settings.recentProjects.insert(settings.recentProjects.begin(), RecentProject{folder, name, when});
    if (settings.recentProjects.size() > kMaxRecentProjects) settings.recentProjects.resize(kMaxRecentProjects);
}

// Takes a project off the recent list.
bool removeRecentProject(MachineSettings& settings, const fs::path& folder)
{
    const std::string key = folderKey(folder);
    return std::erase_if(settings.recentProjects, [&](const RecentProject& r) { return folderKey(r.path) == key; }) > 0;
}

// Takes off the entries whose folder is gone.
std::size_t pruneRecentProjects(MachineSettings& settings)
{
    return std::erase_if(settings.recentProjects, [](const RecentProject& r) {
        std::error_code ec;
        return !fs::is_directory(r.path, ec);
    });
}

// The path of the home screen picture of a project.
fs::path recentThumbnailPath(const fs::path& projectFolder)
{
    std::uint64_t hash = 1469598103934665603ull;
    for (const char c : folderKey(projectFolder)) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ull;
    }
    char name[24];
    std::snprintf(name, sizeof name, "%016llx.png", static_cast<unsigned long long>(hash));
    return settingsFolder() / "thumbnails" / name;
}

// The file form of the settings.
Json settingsToJson(const MachineSettings& settings)
{
    Json json = Json::object();
    json["format"] = std::string(kSettingsFormat);
    json["version"] = kSettingsFormatVersion;
    json["library"] = settings.library ? Json(pathToUtf8(*settings.library)) : Json(nullptr);
    json["projects"] = settings.projects ? Json(pathToUtf8(*settings.projects)) : Json(nullptr);
    json["blender"] = settings.blender ? Json(pathToUtf8(*settings.blender)) : Json(nullptr);
    json["keep_imported_zips"] = settings.keepImportedZips;
    json["triangle_warning"] = settings.triangleWarning;
    json["setup_checked_version"] =
        settings.setupCheckedVersion.empty() ? Json(nullptr) : Json(settings.setupCheckedVersion);
    Json recent = Json::array();
    for (const RecentProject& r : settings.recentProjects) {
        Json entry = Json::object();
        entry["path"] = pathToUtf8(r.path);
        entry["name"] = r.name;
        entry["last_opened"] = formatSessionTime(r.lastOpened);
        recent.push_back(std::move(entry));
    }
    json["recent_projects"] = std::move(recent);
    Json panel = Json::object();
    panel["open"] = settings.sidePanelOpen;
    panel["width"] = settings.sidePanelWidth;
    panel["tab"] = settings.sidePanelTab;
    Json folds = Json::object();
    for (const auto& [title, folded] : settings.sectionFolds) folds[title] = folded;
    panel["folds"] = std::move(folds);
    json["side_panel"] = std::move(panel);
    Json bottom = Json::object();
    bottom["open"] = settings.bottomPanelOpen;
    bottom["height"] = settings.bottomPanelHeight;
    bottom["tab"] = settings.bottomPanelTab;
    json["bottom_panel"] = std::move(bottom);
    Json rail = Json::object();
    rail["pinned"] = settings.railPinned;
    json["rail"] = std::move(rail);
    Json exportPage = Json::object();
    exportPage["own_window"] = settings.exportInOwnWindow;
    json["export_page"] = std::move(exportPage);
    Json windows = Json::object();
    for (const auto& [name, place] : settings.windows) {
        Json entry = Json::object();
        entry["x"] = place.x;
        entry["y"] = place.y;
        entry["width"] = place.width;
        entry["height"] = place.height;
        entry["screen"] = place.screen;
        entry["maximized"] = place.maximized;
        windows[name] = std::move(entry);
    }
    json["windows"] = std::move(windows);
    json["update_check"] = settings.updateCheck;
    json["interface_scale"] = settings.interfaceScale;
    json["autosave_seconds"] = settings.autosaveSeconds;
    json["build_engine"] = std::string(buildEngineName(settings.buildEngine));
    return json;
}

// Reads the file form of the settings.
Status settingsFromJson(const Json& json, MachineSettings& out)
{
    if (!json.is_object()) return fail(ErrorCode::BadFile, "The settings must be a JSON object.", "");

    const auto format = json.find("format");
    if (format == json.end() || !format->is_string() || format->get<std::string>() != kSettingsFormat) {
        return fail(ErrorCode::BadFile, "The file is not a Plynth settings file.", "/format");
    }
    const auto version = json.find("version");
    if (version == json.end() || !version->is_number_integer()) {
        return fail(ErrorCode::BadFile, "The settings file has no version number.", "/version");
    }
    const long long fileVersion = version->get<long long>();
    if (fileVersion > kSettingsFormatVersion) {
        return fail(ErrorCode::UnsupportedVersion,
                    "The settings file was written by a newer Plynth (version " + std::to_string(fileVersion) + ").",
                    "/version");
    }
    if (fileVersion < 1) {
        return fail(ErrorCode::BadFile, "The settings file version is not valid.", "/version");
    }

    static const std::set<std::string> known{"format", "version", "library", "projects", "blender",
                                             "keep_imported_zips", "triangle_warning",
                                             "setup_checked_version", "recent_projects", "side_panel", "windows",
                                             "update_check", "bottom_panel", "rail", "export_page", "interface_scale",
                                             "autosave_seconds", "build_engine"};
    for (const auto& [key, value] : json.items()) {
        const bool dropped = (key == "thumbnail_engine" && fileVersion < 3) || (key == "tour_done" && fileVersion == 4);
        const bool added = ((key == "side_panel" || key == "windows") && fileVersion < 5) ||
                           (key == "update_check" && fileVersion < 6) ||
                           ((key == "bottom_panel" || key == "rail" || key == "export_page") && fileVersion < 7) ||
                           ((key == "interface_scale" || key == "autosave_seconds") && fileVersion < 8) ||
                           (key == "build_engine" && fileVersion < 9);
        if ((!known.count(key) && !dropped) || added) {
            return fail(ErrorCode::BadFile, "Unknown field \"" + key + "\".", "/" + key);
        }
    }
    // A version 4 file may carry the first run tour flag of older versions. It is checked and then dropped.
    if (const auto it = json.find("tour_done"); it != json.end() && !it->is_boolean()) {
        return fail(ErrorCode::BadFile, "\"tour_done\" must be true or false.", "/tour_done");
    }
    // Older files may carry the engine; it is checked and then dropped.
    if (const auto it = json.find("thumbnail_engine"); it != json.end()) {
        const bool valid = it->is_string() && (it->get<std::string>() == "eevee" || it->get<std::string>() == "cycles");
        if (!valid) {
            return fail(ErrorCode::BadFile, "\"thumbnail_engine\" must be \"eevee\" or \"cycles\".", "/thumbnail_engine");
        }
    }

    MachineSettings result;
    Status status;
    if (!readOptionalPath(json, "library", result.library, status)) return status;
    if (!readOptionalPath(json, "projects", result.projects, status)) return status;
    if (!readOptionalPath(json, "blender", result.blender, status)) return status;

    if (const auto it = json.find("keep_imported_zips"); it != json.end()) {
        if (!it->is_boolean()) {
            return fail(ErrorCode::BadFile, "\"keep_imported_zips\" must be true or false.", "/keep_imported_zips");
        }
        result.keepImportedZips = it->get<bool>();
    }
    if (const auto it = json.find("triangle_warning"); it != json.end()) {
        if (!it->is_number_integer() || it->get<long long>() < 1) {
            return fail(ErrorCode::BadFile, "\"triangle_warning\" must be a whole number of at least 1.",
                        "/triangle_warning");
        }
        result.triangleWarning = it->get<long long>();
    }
    if (const auto it = json.find("setup_checked_version"); it != json.end() && !it->is_null()) {
        if (!it->is_string()) {
            return fail(ErrorCode::BadFile, "\"setup_checked_version\" must be text or null.", "/setup_checked_version");
        }
        result.setupCheckedVersion = it->get<std::string>();
    }
    if (const auto it = json.find("update_check"); it != json.end()) {
        if (!it->is_boolean()) return fail(ErrorCode::BadFile, "\"update_check\" must be true or false.", "/update_check");
        result.updateCheck = it->get<bool>();
    }
    if (!readSidePanel(json, fileVersion, result, status)) return status;
    if (!readBottomPanel(json, fileVersion, result, status)) return status;
    if (!readInterfaceFields(json, result, status)) return status;
    if (!readBuildEngine(json, result, status)) return status;
    if (!readRail(json, result, status)) return status;
    if (!readExportPage(json, result, status)) return status;
    if (!readWindowPlaces(json, result, status)) return status;
    if (const auto it = json.find("recent_projects"); it != json.end()) {
        if (fileVersion < 2) return fail(ErrorCode::BadFile, "Unknown field \"recent_projects\".", "/recent_projects");
        if (!it->is_array() || it->size() > kMaxRecentProjects) {
            return fail(ErrorCode::BadFile, "\"recent_projects\" must be a list of at most 30 projects.", "/recent_projects");
        }
        for (std::size_t i = 0; i < it->size(); ++i) {
            const Json& entry = (*it)[i];
            const std::string at = "/recent_projects/" + std::to_string(i);
            if (!entry.is_object()) return fail(ErrorCode::BadFile, "A recent project must be an object.", at);
            for (const auto& [key, value] : entry.items()) {
                if (key != "path" && key != "name" && key != "last_opened") {
                    return fail(ErrorCode::BadFile, "Unknown field \"" + key + "\".", at + "/" + key);
                }
            }
            const auto path = entry.find("path");
            if (path == entry.end() || !path->is_string() || path->get<std::string>().empty()) {
                return fail(ErrorCode::BadFile, "\"path\" must be a folder path.", at + "/path");
            }
            const auto name = entry.find("name");
            if (name == entry.end() || !name->is_string()) return fail(ErrorCode::BadFile, "\"name\" must be text.", at + "/name");
            const auto opened = entry.find("last_opened");
            const auto time = opened != entry.end() && opened->is_string() ? parseSessionTime(opened->get<std::string>()) : std::nullopt;
            if (!time) return fail(ErrorCode::BadFile, "\"last_opened\" must be a time like 2026-01-31T12:00:00Z.", at + "/last_opened");
            result.recentProjects.push_back({pathFromUtf8(path->get<std::string>()), name->get<std::string>(), *time});
        }
    }
    out = std::move(result);
    return {};
}

// Reads settings from a file.
SettingsLoad loadSettings(const fs::path& file)
{
    return loadSettings(file, [](const fs::path& path, std::error_code& ec) { return fs::exists(path, ec); });
}

// Reads settings from a file, asking the given check whether it is there.
SettingsLoad loadSettings(const fs::path& file, const FileExistsCheck& exists)
{
    SettingsLoad result;
    std::error_code ec;
    const bool present = exists(file, ec);
    if (ec) {
        result.status = fail(ErrorCode::CannotRead, "The settings file " + pathToUtf8(file) + " could not be checked: " + ec.message());
        return result;
    }
    if (!present) return result;

    std::string text;
    if (!readText(file, text)) {
        result.status = fail(ErrorCode::CannotRead, "The settings file " + pathToUtf8(file) + " could not be opened.");
        return result;
    }
    result.exists = true;
    const Json json = Json::parse(text, nullptr, false);
    if (json.is_discarded()) {
        result.status = fail(ErrorCode::BadFile, "The settings file " + pathToUtf8(file) + " is not valid JSON.");
        return result;
    }
    MachineSettings settings;
    result.status = settingsFromJson(json, settings);
    if (result.status.ok()) result.settings = std::move(settings);
    return result;
}

// Reads settingsFile().
SettingsLoad loadSettings()
{
    return loadSettings(settingsFile());
}

// Writes settings through a temporary file and a rename.
Status saveSettings(const MachineSettings& settings, const fs::path& file)
{
    std::error_code ec;
    if (file.has_parent_path()) fs::create_directories(file.parent_path(), ec);
    if (ec) return fail(ErrorCode::CannotWrite, "The folder " + pathToUtf8(file.parent_path()) + " could not be created.");
    const std::string text = settingsToJson(settings).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
    // Changed settings may name another Blender, so Open in Blender checks again.
    forgetBlenderChoice();
    return fileio::writeAtomic(file, text);
}

// Writes settingsFile().
Status saveSettings(const MachineSettings& settings)
{
    return saveSettings(settings, settingsFile());
}

}

#include "plynth/core/UnrealPlugin.h"

#include "FileIo.h"
#include "Sha1.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/UnrealLink.h"
#include "plynth/core/native/LinkBundle.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <fstream>
#include <iterator>
#include <vector>

namespace plynth {

namespace fs = std::filesystem;

namespace {

using Json = nlohmann::ordered_json;

constexpr const char* kPluginName = "PlynthLink";
constexpr const char* kMarker = ".plynth_plugin_hash";
constexpr const char* kModuleFile = "UnrealEditor-PlynthLink.dll";
constexpr const char* kSkipped[] = {"Binaries", "Intermediate", "Saved", "Prebuilt"};

bool skipped(const std::string& name)
{
    return std::any_of(std::begin(kSkipped), std::end(kSkipped), [&](const char* s) { return name == s; });
}

// The files under source, relative with "/", in the order the Python installer walks them: a folder's files first, each
// sorted, then its folders one by one.
void collect(const fs::path& folder, const fs::path& source, std::vector<std::string>& out)
{
    std::error_code ec;
    std::vector<std::string> files;
    std::vector<fs::path> folders;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_directory(ec)) {
            if (!skipped(pathToUtf8(it->path().filename()))) folders.push_back(it->path());
        } else {
            files.push_back(pathToUtf8(it->path().filename()));
        }
    }
    std::sort(files.begin(), files.end());
    std::sort(folders.begin(), folders.end(), [](const fs::path& a, const fs::path& b) { return pathToUtf8(a.filename()) < pathToUtf8(b.filename()); });
    for (const std::string& name : files) out.push_back(pathToUtf8(fs::relative(folder / pathFromUtf8(name), source)));
    for (const fs::path& sub : folders) collect(sub, source, out);
}

std::vector<std::string> sourceFiles(const fs::path& source)
{
    std::vector<std::string> out;
    collect(source, source, out);
    for (std::string& file : out) std::replace(file.begin(), file.end(), '\\', '/');
    return out;
}

bool readBytes(const fs::path& file, std::string& out)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

// A fingerprint of the sources, the same one the Python installer makes.
bool sourceHash(const fs::path& source, const std::vector<std::string>& files, std::string& out)
{
    Sha1 sha;
    for (const std::string& relative : files) {
        sha.add(relative);
        std::string bytes;
        if (!readBytes(source / pathFromUtf8(relative), bytes)) return false;
        sha.add(bytes);
    }
    out = sha.finish();
    return true;
}

// The "major.minor" of an engine version text, or empty.
std::string minorVersion(std::string_view text)
{
    const std::size_t first = text.find('.');
    if (first == std::string_view::npos || first == 0) return {};
    const std::size_t second = text.find('.', first + 1);
    const std::string_view minor = text.substr(first + 1, second == std::string_view::npos ? std::string_view::npos : second - first - 1);
    const auto digits = [](std::string_view t) { return !t.empty() && std::all_of(t.begin(), t.end(), [](char c) { return c >= '0' && c <= '9'; }); };
    if (!digits(text.substr(0, first)) || !digits(minor)) return {};
    return std::string(text.substr(0, first)) + "." + std::string(minor);
}

fs::path findUproject(const fs::path& path)
{
    std::error_code ec;
    if (fs::is_regular_file(path, ec) && pathToUtf8(path.extension()) == ".uproject") return path;
    std::vector<fs::path> found;
    for (fs::directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() == L".uproject") found.push_back(it->path());
    }
    std::sort(found.begin(), found.end());
    return found.empty() ? fs::path() : found.front();
}

// The plugins a send needs switched on in the project: Plynth Link and Unreal's Python plugin it runs the steps with.
constexpr const char* kNeededPlugins[] = {"PlynthLink", "PythonScriptPlugin"};

// True when the file exists and Windows marks it read only, so writing it would fail.
bool readOnly(const fs::path& file)
{
    std::error_code ec;
    if (!fs::exists(file, ec)) return false;
    const fs::perms perms = fs::status(file, ec).permissions();
    return !ec && (perms & fs::perms::owner_write) == fs::perms::none;
}

// True when the project file's plugin list switches the named plugin on.
bool pluginOn(const Json& project, std::string_view name)
{
    if (!project.is_object() || !project.contains("Plugins") || !project["Plugins"].is_array()) return false;
    for (const Json& entry : project["Plugins"]) {
        if (entry.is_object() && entry.value("Name", std::string()) == name && entry.value("Enabled", false)) return true;
    }
    return false;
}

// Switches on in the project file every plugin the send needs, and adds the names it switched on to added.
Status enableInProject(const fs::path& uproject, std::vector<std::string>& added)
{
    std::string text;
    if (!readBytes(uproject, text)) return fail(ErrorCode::CannotRead, "The project file " + pathToUtf8(uproject) + " could not be read.");
    Json project = Json::parse(text, nullptr, false);
    if (!project.is_object()) return fail(ErrorCode::BadFile, "The project file " + pathToUtf8(uproject) + " is not valid JSON.");
    Json& plugins = project["Plugins"];
    if (!plugins.is_array()) plugins = Json::array();
    std::vector<std::string> now;
    for (const char* name : kNeededPlugins) {
        if (pluginOn(project, name)) continue;
        bool found = false;
        for (Json& entry : plugins) {
            if (entry.is_object() && entry.value("Name", std::string()) == name) {
                entry["Enabled"] = true;
                found = true;
            }
        }
        if (!found) plugins.push_back(Json{{"Name", name}, {"Enabled", true}});
        now.push_back(name);
    }
    if (now.empty()) return {};
    if (readOnly(uproject)) return fail(ErrorCode::CannotWrite, "The project file " + pathToUtf8(uproject) + " is read only. Make it writable, then install again.");
    if (const Status written = fileio::writeAtomic(uproject, project.dump(1, '\t') + "\n"); !written.ok()) return written;
    added.insert(added.end(), now.begin(), now.end());
    return {};
}


// The Prebuilt folder for an engine minor version when it holds the built module; a folder without it would make
// Unreal ask to rebuild the plugin, so it counts as no prebuilt plugin.
fs::path prebuiltFolder(const fs::path& source, const std::string& minor)
{
    std::error_code ec;
    if (minor.empty()) return {};
    const fs::path folder = source / "Prebuilt" / pathFromUtf8(minor);
    return fs::is_regular_file(folder / "Binaries" / "Win64" / kModuleFile, ec) ? folder : fs::path();
}

// Plynth's own plugin folder: the one given, else beside the Unreal scripts. Empty when it is not there.
fs::path pluginSource(const fs::path& given)
{
    std::error_code ec;
    fs::path source = given;
    if (source.empty()) {
        const fs::path scripts = unrealScriptsFolder();
        if (!scripts.empty()) source = scripts / kPluginName;
    }
    return !source.empty() && fs::is_regular_file(source / "PlynthLink.uplugin", ec) ? source : fs::path();
}

// The VersionName of a .uplugin file, or empty.
std::string versionName(const fs::path& uplugin)
{
    std::string text;
    if (!readBytes(uplugin, text)) return {};
    const Json json = Json::parse(text, nullptr, false);
    return json.is_object() && json.contains("VersionName") && json["VersionName"].is_string() ? json["VersionName"].get<std::string>() : std::string();
}

// The project file's engine association, such as "5.9", or empty for a source built engine.
std::string engineAssociation(const fs::path& uproject)
{
    std::string text;
    if (!readBytes(uproject, text)) return {};
    const Json json = Json::parse(text, nullptr, false);
    return json.is_object() && json.contains("EngineAssociation") && json["EngineAssociation"].is_string()
               ? json["EngineAssociation"].get<std::string>() : std::string();
}

// True when the project file switches the named plugin on.
bool enabledIn(const fs::path& uproject, std::string_view name)
{
    std::string text;
    if (!readBytes(uproject, text)) return false;
    return pluginOn(Json::parse(text, nullptr, false), name);
}

// The marker text a current copy holds: the source fingerprint, and whether the prebuilt module went along.
bool wantedMarker(const fs::path& source, const std::vector<std::string>& files, const fs::path& prebuilt, std::string& out)
{
    std::string hash;
    if (!sourceHash(source, files, hash)) return false;
    out = hash + (prebuilt.empty() ? "" : ":prebuilt");
    return true;
}

std::string readMarker(const fs::path& target)
{
    std::string kept;
    readBytes(target / kMarker, kept);
    while (!kept.empty() && (kept.back() == '\n' || kept.back() == '\r' || kept.back() == ' ')) kept.pop_back();
    return kept;
}

}

std::string_view unrealPluginStateName(const UnrealPluginState& state)
{
    if (!state.present) return "missing";
    if (!state.current) return "old";
    return state.enabled && state.python ? "installed" : "off";
}

UnrealPluginState unrealPluginState(const fs::path& projectFolder, std::string_view engineVersion, const fs::path& given)
{
    UnrealPluginState state;
    std::error_code ec;
    const fs::path source = pluginSource(given);
    if (source.empty()) {
        state.status = fail(ErrorCode::NotFound, "The Plynth plugin for Unreal Engine was not found. Install Plynth again.");
        return state;
    }
    state.uproject = findUproject(projectFolder);
    if (state.uproject.empty()) {
        state.status = fail(ErrorCode::NotFound, "There is no .uproject file in " + pathToUtf8(projectFolder) + ".");
        return state;
    }
    state.engineVersion = engineVersion.empty() ? engineAssociation(state.uproject) : std::string(engineVersion);
    const fs::path prebuilt = prebuiltFolder(source, minorVersion(state.engineVersion));
    state.prebuilt = !prebuilt.empty();
    state.shippedVersion = versionName(source / "PlynthLink.uplugin");
    const fs::path target = state.uproject.parent_path() / "Plugins" / kPluginName;
    state.present = fs::is_regular_file(target / "PlynthLink.uplugin", ec);
    state.enabled = enabledIn(state.uproject, kPluginName);
    state.python = enabledIn(state.uproject, "PythonScriptPlugin");
    if (state.present) {
        state.installedVersion = versionName(target / "PlynthLink.uplugin");
        std::string wanted;
        if (!wantedMarker(source, sourceFiles(source), prebuilt, wanted)) {
            state.status = fail(ErrorCode::CannotRead, "The Plynth plugin files could not be read from " + pathToUtf8(source) + ".");
            return state;
        }
        state.current = readMarker(target) == wanted;
    }
    return state;
}

UnrealPluginResult installUnrealPlugin(const fs::path& projectFolder, std::string_view engineVersion, const fs::path& given)
{
    UnrealPluginResult result;
    std::error_code ec;
    const fs::path source = pluginSource(given);
    if (source.empty()) {
        result.status = fail(ErrorCode::NotFound, "The Plynth plugin for Unreal Engine was not found. Install Plynth again.");
        return result;
    }
    const fs::path uproject = findUproject(projectFolder);
    if (uproject.empty()) {
        result.status = fail(ErrorCode::NotFound, "There is no .uproject file in " + pathToUtf8(projectFolder) + ".");
        return result;
    }
    const std::string version = engineVersion.empty() ? engineAssociation(uproject) : std::string(engineVersion);
    const std::string minor = minorVersion(version);
    if (minor.empty() && !engineVersion.empty()) {
        result.status = fail(ErrorCode::InvalidValue, "\"" + std::string(engineVersion) + "\" is not an engine version such as 5.9 or 5.9.0.");
        return result;
    }
    const fs::path target = uproject.parent_path() / "Plugins" / kPluginName;
    const fs::path prebuilt = prebuiltFolder(source, minor);
    const std::vector<std::string> files = sourceFiles(source);
    std::string wanted;
    if (!wantedMarker(source, files, prebuilt, wanted)) {
        result.status = fail(ErrorCode::CannotRead, "The Plynth plugin files could not be read from " + pathToUtf8(source) + ".");
        return result;
    }
    const std::string kept = readMarker(target);
    if (const Status status = enableInProject(uproject, result.enabledPlugins); !status.ok()) {
        result.status = status;
        return result;
    }
    result.installed = !result.enabledPlugins.empty();
    if (kept == wanted) return result;
    fs::remove_all(target, ec);
    for (const std::string& relative : files) {
        const fs::path destination = target / pathFromUtf8(relative);
        fs::create_directories(destination.parent_path(), ec);
        fs::copy_file(source / pathFromUtf8(relative), destination, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            result.status = fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(destination) + " could not be written.");
            return result;
        }
    }
    if (!prebuilt.empty()) fs::copy(prebuilt, target, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    if (const Status marked = fileio::writeAtomic(target / kMarker, wanted + "\n"); !marked.ok()) {
        result.status = marked;
        return result;
    }
    result.copied = true;
    result.installed = true;
    return result;
}

fs::path unrealProjectFolder(const fs::path& path)
{
    std::string extension = pathToUtf8(path.extension());
    for (char& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return extension == ".uproject" ? path.parent_path() : path;
}

bool sameUnrealFolder(const fs::path& a, const fs::path& b)
{
    const auto key = [](const fs::path& folder) {
        std::string text = pathToUtf8(folder.lexically_normal());
        for (char& c : text) c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        while (!text.empty() && text.back() == '/') text.pop_back();
        return text;
    };
    return !a.empty() && key(a) == key(b);
}

UnrealPluginCheck checkUnrealPlugin(const fs::path& projectFolder, const std::vector<UnrealEditorNode>& editors)
{
    UnrealPluginCheck check;
    const fs::path folder = unrealProjectFolder(projectFolder);
    for (const UnrealEditorNode& editor : editors) {
        if (!check.editor && sameUnrealFolder(editor.projectRoot, folder)) check.editor = editor;
    }
    check.state = unrealPluginState(folder, check.editor ? std::string_view(check.editor->engineVersion) : std::string_view());
    if (check.editor) check.loaded = check.editor->port != 0 && check.editor->protocol == kLinkBundleVersion;
    return check;
}

UnrealProjectChoice chooseUnrealProject(const fs::path& named, const fs::path& linked, const std::vector<UnrealEditorNode>& open)
{
    UnrealProjectChoice choice;
    if (!named.empty()) {
        choice.folder = unrealProjectFolder(named);
        return choice;
    }
    for (const UnrealEditorNode& editor : open) {
        if (sameUnrealFolder(linked, editor.projectRoot)) {
            choice.folder = editor.projectRoot;
            return choice;
        }
    }
    std::vector<fs::path> folders;
    std::string names;
    for (const UnrealEditorNode& editor : open) {
        if (std::none_of(folders.begin(), folders.end(), [&](const fs::path& f) { return sameUnrealFolder(f, editor.projectRoot); })) {
            folders.push_back(editor.projectRoot);
            names += (names.empty() ? "" : ", ") + editor.projectName;
        }
    }
    if (folders.size() == 1) {
        choice.folder = folders.front();
    } else if (folders.size() > 1) {
        choice.status = fail(ErrorCode::InvalidValue, "Several Unreal projects are open: " + names + ". Name the one to use.");
    } else if (!linked.empty()) {
        choice.folder = linked;
    } else {
        choice.status = fail(ErrorCode::NotFound, "No Unreal editor is open. Open your project in Unreal, or name its .uproject file.");
    }
    return choice;
}

Status checkUnrealPluginReady(const UnrealEditorNode& editor)
{
    std::error_code ec;
    if (!editor.projectRoot.empty() && fs::is_directory(editor.projectRoot, ec)) {
        const UnrealPluginState state = unrealPluginState(editor.projectRoot, editor.engineVersion);
        if (state.status.ok()) {
            if (!state.present || !state.enabled || !state.python) return fail(ErrorCode::EnginePluginMissing, std::string(kUnrealPluginNotInstalled));
            if (!state.current) return fail(ErrorCode::EnginePluginMissing, std::string(kUnrealPluginOld));
        }
    }
    if (editor.port == 0) return fail(ErrorCode::EnginePluginMissing, std::string(kUnrealPluginNotLoaded));
    if (editor.protocol != kLinkBundleVersion) return fail(ErrorCode::EnginePluginMissing, std::string(kUnrealPluginOldLoaded));
    return {};
}

}

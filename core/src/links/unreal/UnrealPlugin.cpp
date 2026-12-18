#include "plynth/core/UnrealPlugin.h"

#include "FileIo.h"
#include "Sha1.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/UnrealLink.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <vector>

namespace plynth {

namespace fs = std::filesystem;

namespace {

using Json = nlohmann::ordered_json;

constexpr const char* kPluginName = "PlynthLink";
constexpr const char* kMarker = ".plynth_plugin_hash";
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

// Adds the plugin to the project file's plugin list, enabled. Sets changed when the file was written.
Status enableInProject(const fs::path& uproject, bool& changed)
{
    std::string text;
    if (!readBytes(uproject, text)) return fail(ErrorCode::CannotRead, "The project file " + pathToUtf8(uproject) + " could not be read.");
    Json project = Json::parse(text, nullptr, false);
    if (!project.is_object()) return fail(ErrorCode::BadFile, "The project file " + pathToUtf8(uproject) + " is not valid JSON.");
    Json& plugins = project["Plugins"];
    if (!plugins.is_array()) plugins = Json::array();
    for (Json& entry : plugins) {
        if (entry.is_object() && entry.value("Name", std::string()) == kPluginName) {
            if (entry.value("Enabled", false)) return {};
            entry["Enabled"] = true;
            changed = true;
            return fileio::writeAtomic(uproject, project.dump(1, '\t') + "\n");
        }
    }
    plugins.push_back(Json{{"Name", kPluginName}, {"Enabled", true}});
    changed = true;
    return fileio::writeAtomic(uproject, project.dump(1, '\t') + "\n");
}

}

UnrealPluginResult installUnrealPlugin(const fs::path& projectFolder, std::string_view engineVersion, const fs::path& given)
{
    UnrealPluginResult result;
    std::error_code ec;
    fs::path source = given;
    if (source.empty()) {
        const fs::path scripts = unrealScriptsFolder();
        if (!scripts.empty()) source = scripts / kPluginName;
    }
    if (source.empty() || !fs::is_regular_file(source / "PlynthLink.uplugin", ec)) {
        result.status = fail(ErrorCode::NotFound, "The Plynth plugin for Unreal Engine was not found. Install Plynth again.");
        return result;
    }
    const std::string minor = minorVersion(engineVersion);
    if (minor.empty()) {
        result.status = fail(ErrorCode::InvalidValue, "\"" + std::string(engineVersion) + "\" is not an engine version such as 5.9 or 5.9.0.");
        return result;
    }
    const fs::path uproject = findUproject(projectFolder);
    if (uproject.empty()) {
        result.status = fail(ErrorCode::NotFound, "There is no .uproject file in " + pathToUtf8(projectFolder) + ".");
        return result;
    }
    const fs::path target = uproject.parent_path() / "Plugins" / kPluginName;
    const fs::path prebuilt = source / "Prebuilt" / pathFromUtf8(minor);
    const std::vector<std::string> files = sourceFiles(source);
    std::string hash;
    if (!sourceHash(source, files, hash)) {
        result.status = fail(ErrorCode::CannotRead, "The Plynth plugin files could not be read from " + pathToUtf8(source) + ".");
        return result;
    }
    const std::string wanted = hash + (fs::is_directory(prebuilt, ec) ? ":prebuilt" : "");

    std::string kept;
    readBytes(target / kMarker, kept);
    while (!kept.empty() && (kept.back() == '\n' || kept.back() == '\r' || kept.back() == ' ')) kept.pop_back();
    bool enabled = false;
    if (const Status status = enableInProject(uproject, enabled); !status.ok()) {
        result.status = status;
        return result;
    }
    if (kept == wanted) {
        result.installed = enabled;
        return result;
    }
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
    if (fs::is_directory(prebuilt, ec)) fs::copy(prebuilt, target, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    if (const Status marked = fileio::writeAtomic(target / kMarker, wanted + "\n"); !marked.ok()) {
        result.status = marked;
        return result;
    }
    result.installed = true;
    return result;
}

}

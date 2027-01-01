#include "BuildFixtures.h"
#include "FakeBlender.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Blender.h>
#include <plynth/core/BlenderJob.h>
#include <plynth/core/Build.h>
#include <plynth/core/ProjectFiles.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <process.h>
#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <memory>
#include <regex>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

using Names = std::vector<std::string>;
using EnvList = std::vector<std::unique_ptr<ScopedEnv>>;

// The value of an environment variable.
fs::path variablePath(const std::string& name)
{
    const std::wstring wide = widenUtf8(name);
    const DWORD size = GetEnvironmentVariableW(wide.c_str(), nullptr, 0);
    if (size == 0) return {};
    std::wstring value(size, L'\0');
    value.resize(GetEnvironmentVariableW(wide.c_str(), value.data(), size));
    return fs::path(value);
}

// A path in one spelling, worked out from its text alone.
std::wstring spelling(const fs::path& path)
{
    std::wstring text = path.lexically_normal().generic_wstring();
    while (!text.empty() && text.back() == L'/') text.pop_back();
    for (wchar_t& c : text) c = static_cast<wchar_t>(std::towlower(c));
    return text;
}

// Says whether a path lies below a folder, by the text alone.
bool insideFolder(const fs::path& path, const fs::path& folder)
{
    if (path.empty() || folder.empty() || !path.is_absolute()) return false;
    const std::wstring outer = spelling(folder) + L"/";
    return spelling(path).rfind(outer, 0) == 0;
}

// Writes a file, making its folder.
void writeText(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}

// Every entry below a folder with its attributes, write time and content.
Names treeState(const fs::path& folder)
{
    Names out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::string line = pathToUtf8(it->path().lexically_relative(folder));
        line += "|" + std::to_string(GetFileAttributesW(it->path().c_str()) & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_REPARSE_POINT));
        if (fs::is_regular_file(it->symlink_status())) {
            line += "|" + std::to_string(it->last_write_time().time_since_epoch().count()) + "|" + readTextFile(it->path());
        }
        out.push_back(line);
    }
    std::sort(out.begin(), out.end());
    return out;
}

// A made-up user and a fake Blender, all in one temporary folder.
struct RunScratch {
    explicit RunScratch(const std::string& tag) : user(tag), root(user.tmp.path())
    {
        for (const char* name : {"local", "home", "xdg", "settings", "work", "samples/shapes", "samples/generators"}) {
            fs::create_directories(root / name);
        }
        exe = makeFakeBlender(root / "blender", "5.2.0");
        scripts = makeFakeScripts(root / "scripts");
        set("LOCALAPPDATA", root / "local");
        set("HOME", root / "home");
        set("XDG_DATA_HOME", root / "xdg");
        set("PLYNTH_CONFIG_DIR", root / "settings");
        set("PLYNTH_BLENDER", exe);
        set("PLYNTH_BLENDER_SCRIPTS", scripts);
        set("PLYNTH_SAMPLES", root / "samples");
        for (const char* name : {"FAKE_BLENDER_MODE", "FAKE_BLENDER_ADDONS", "FAKE_BLENDER_BLENDERKIT", "PLYNTH_BLENDER_THREADS"}) {
            set(name, {});
        }
        install.executable = exe;
        install.version = BlenderVersion{5, 2, 0};
        install.support = BlenderSupport::Supported;
    }

    // Points one variable at a path of this test.
    void set(const char* name, const fs::path& value)
    {
        envs.push_back(std::make_unique<ScopedEnv>(name, pathToUtf8(value)));
    }

    // What every folder a run must leave alone holds.
    Names state() const
    {
        Names all;
        for (const char* name : {"user", "appdata", "profile", "local", "home", "xdg", "resources", "other", "blender/portable"}) {
            all.push_back(std::string("[") + name + "]");
            const Names part = treeState(root / name);
            all.insert(all.end(), part.begin(), part.end());
        }
        return all;
    }

    IsolatedUser user;
    fs::path root;
    fs::path exe;
    fs::path scripts;
    BlenderInstall install;
    EnvList envs;
};

// Stops the case unless every folder the code under test could work out lies in its temporary folder.
void requireFakeUser(const RunScratch& s)
{
    for (const char* name : {"APPDATA", "LOCALAPPDATA", "USERPROFILE", "HOME", "TEMP", "TMP", "PLYNTH_BLENDER_PRIVATE", "PLYNTH_CONFIG_DIR"}) {
        INFO(name);
        REQUIRE(insideFolder(variablePath(name), s.root));
    }
    for (const char* name : {"XDG_DATA_HOME", "BLENDER_USER_RESOURCES", "BLENDER_USER_CONFIG", "BLENDER_USER_SCRIPTS",
                             "BLENDER_USER_EXTENSIONS", "BLENDER_USER_DATAFILES"}) {
        INFO(name);
        const fs::path value = variablePath(name);
        REQUIRE((value.empty() || insideFolder(value, s.root)));
    }
    REQUIRE(insideFolder(s.install.executable, s.root));
    const BlenderUserFolders folders = blenderUserFolders(s.install);
    for (const fs::path& folder : {folders.config, folders.scripts, folders.extensions, folders.blenderKitData}) {
        INFO(pathToUtf8(folder));
        REQUIRE(insideFolder(folder, s.root));
    }
    REQUIRE((folders.datafiles.empty() || insideFolder(folders.datafiles, s.root)));
}


// The lines of a log the fake Blender wrote beside its program.
Names fakeLog(const fs::path& exe, const char* name)
{
    Names lines;
    std::ifstream in(exe.parent_path() / name, std::ios::binary);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty()) lines.push_back(line);
    }
    return lines;
}

// One user variable of the last job the fake Blender was started for.
fs::path childVariable(const fs::path& exe, const std::string& name)
{
    fs::path value;
    for (const std::string& line : fakeLog(exe, "fake_env.log")) {
        if (line.rfind("job|", 0) != 0) continue;
        const std::string key = "|" + name + "=";
        const std::size_t at = line.find(key);
        REQUIRE(at != std::string::npos);
        const std::size_t start = at + key.size();
        value = pathFromUtf8(line.substr(start, line.find('|', start) - start));
    }
    return value;
}

// Checks the five user variables that are always the shared private folder.
void requirePrivateFolders(const RunScratch& s)
{
    const fs::path shared = s.root / "private";
    REQUIRE(spelling(childVariable(s.exe, "BLENDER_USER_RESOURCES")) == spelling(shared));
    REQUIRE(spelling(childVariable(s.exe, "BLENDER_USER_CONFIG")) == spelling(shared / "config"));
    REQUIRE(spelling(childVariable(s.exe, "BLENDER_USER_SCRIPTS")) == spelling(shared / "scripts"));
    REQUIRE(spelling(childVariable(s.exe, "BLENDER_USER_EXTENSIONS")) == spelling(shared / "extensions"));
    REQUIRE(spelling(childVariable(s.exe, "BLENDER_USER_DATAFILES")) == spelling(shared / "datafiles"));
}

// Runs a job after checking that only made-up folders can be reached.
BlenderJobRun runFakeJob(const RunScratch& s, const Json& job, const BlenderRunOptions& options)
{
    requireFakeUser(s);
    return runBlenderJob(s.exe, job, s.root / "work" / "run", options);
}

// The arguments of each job the fake Blender was started for, as one list per start.
std::vector<Names> jobArguments(const fs::path& exe)
{
    std::vector<Names> starts;
    for (const std::string& line : fakeLog(exe, "fake_args.log")) {
        Names words;
        for (std::size_t at = 0;;) {
            const std::size_t end = line.find('|', at);
            words.push_back(line.substr(at, end == std::string::npos ? end : end - at));
            if (end == std::string::npos) break;
            at = end + 1;
        }
        if (std::find(words.begin(), words.end(), "--job") != words.end()) starts.push_back(std::move(words));
    }
    return starts;
}

// The arguments that come before --python.
Names beforePython(const Names& words)
{
    const auto python = std::find(words.begin(), words.end(), "--python");
    REQUIRE(python != words.end());
    return Names(words.begin(), python);
}

// How often a word is in a list.
int timesListed(const Names& words, const std::string& word)
{
    return static_cast<int>(std::count(words.begin(), words.end(), word));
}


}

TEST_CASE("the test program keeps every user folder in its own scratch root", "[blenderjob][safety]")
{
    // Nothing here opens or looks for a folder, so it is safe also when the guard is not there.
    const fs::path temp = variablePath("TEMP").lexically_normal();
    const fs::path root = (temp.has_filename() ? temp : temp.parent_path()).parent_path();
    // The setup names the root after this process, so the parent of some other temp folder never passes.
    const std::string rootName = pathToUtf8(root.filename());
    INFO(rootName);
    REQUIRE(std::regex_match(rootName, std::regex("plynth-" + std::to_string(_getpid()) + "-(0|[1-9][0-9]*)")));
    for (const char* name : {"APPDATA", "LOCALAPPDATA", "USERPROFILE", "HOME", "XDG_DATA_HOME", "PLYNTH_BLENDER_PRIVATE",
                             "PLYNTH_CONFIG_DIR", "BLENDER_USER_RESOURCES", "BLENDER_USER_CONFIG", "BLENDER_USER_SCRIPTS",
                             "BLENDER_USER_EXTENSIONS", "BLENDER_USER_DATAFILES", "TMP"}) {
        INFO(name);
        REQUIRE(insideFolder(variablePath(name), root));
    }
    BlenderInstall install;
    install.executable = root / "blender" / "blender.exe";
    install.version = BlenderVersion{5, 2, 0};
    const BlenderUserFolders folders = blenderUserFolders(install);
    for (const fs::path& folder : {folders.config, folders.scripts, folders.extensions, folders.blenderKitData}) {
        REQUIRE(insideFolder(folder, root));
    }
    REQUIRE((folders.datafiles.empty() || insideFolder(folders.datafiles, root)));
}


TEST_CASE("the probe job runs with factory startup in the shared private folders", "[blenderjob][safety]")
{
    RunScratch s("blenderjob-probe");
    BlenderRunOptions options;
    options.scriptsFolder = s.scripts;
    options.factoryStartup = false;
    requireFakeUser(s);
    const Json job = makeProbeJob(blenderUserFolders(s.install), "probe-00000001", s.root / "work" / "run" / "result.json");
    requireOk(runFakeJob(s, job, options).status);
    requirePrivateFolders(s);
    for (const std::string& line : fakeLog(s.exe, "fake_args.log")) REQUIRE(line.find("--factory-startup") != std::string::npos);
}


TEST_CASE("asking for the version never asks for offline mode", "[blenderjob]")
{
    RunScratch s("blenderjob-version");
    const ScopedEnv cap(std::string(kBlenderThreadsVariable), "6");
    requireFakeUser(s);
    REQUIRE(inspectBlender(s.exe).usable());
    const Names lines = fakeLog(s.exe, "fake_args.log");
    REQUIRE(lines.size() == 1);
    REQUIRE(lines[0].find("--offline-mode") == std::string::npos);
    REQUIRE(lines[0].find("|-t|") == std::string::npos);
}






TEST_CASE("the probe job still has four folders", "[blenderjob]")
{
    RunScratch s("blenderjob-probe-job");
    requireFakeUser(s);
    const BlenderUserFolders folders = blenderUserFolders(s.install);
    REQUIRE_FALSE(folders.datafiles.empty());
    const nlohmann::json job =
        nlohmann::json::parse(makeProbeJob(folders, "probe-00000001", s.root / "work" / "result.json").dump());
    Names keys;
    for (const auto& entry : job.at("params").at("user_folders").items()) keys.push_back(entry.key());
    std::sort(keys.begin(), keys.end());
    REQUIRE(keys == Names{"blenderkit_data", "config", "extensions", "scripts"});
    REQUIRE(schemaProblem("blender-job.schema.json", job).empty());
}


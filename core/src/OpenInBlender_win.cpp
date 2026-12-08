#include "plynth/core/OpenInBlender.h"

#include "plynth/core/Blender.h"
#include "plynth/core/Build.h"
#include "plynth/core/ProjectFiles.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <mutex>
#include <optional>
#include <string>
#include <system_error>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// The last Blender this process picked for Open in Blender, with what it was picked from and how its blender.exe
// looked then.
struct CachedChoice {
    std::optional<fs::path> option;
    std::optional<fs::path> setting;
    std::wstring variable;
    BlenderChoice choice;
    std::uintmax_t size = 0;
    fs::file_time_type written;
};

std::mutex cacheMutex;
std::optional<CachedChoice> cachedChoice;

// The PLYNTH_BLENDER variable, empty when not set.
std::wstring blenderVariable()
{
    wchar_t buffer[1024] = {};
    const DWORD length = GetEnvironmentVariableW(L"PLYNTH_BLENDER", buffer, 1024);
    return length > 0 && length < 1024 ? std::wstring(buffer, length) : std::wstring();
}

// Picks the Blender as chooseBlender does, but reuses the last answer while the option, the setting and the
// variable are the same and blender.exe has the same size and write time, so a second Open in Blender does not
// run blender --version again.
BlenderChoice chooseBlenderOnce(const std::optional<fs::path>& option, const MachineSettings& settings)
{
    const std::wstring variable = blenderVariable();
    {
        std::lock_guard lock(cacheMutex);
        if (cachedChoice && cachedChoice->option == option && cachedChoice->setting == settings.blender &&
            cachedChoice->variable == variable) {
            std::error_code sizeError;
            std::error_code timeError;
            const fs::path& exe = cachedChoice->choice.install.executable;
            const std::uintmax_t size = fs::file_size(exe, sizeError);
            const fs::file_time_type written = fs::last_write_time(exe, timeError);
            if (!sizeError && !timeError && size == cachedChoice->size && written == cachedChoice->written)
                return cachedChoice->choice;
        }
    }
    BlenderChoice choice = chooseBlender(option, settings);
    if (choice.status.ok()) {
        std::error_code sizeError;
        std::error_code timeError;
        CachedChoice entry{option, settings.blender, variable, choice, 0, {}};
        entry.size = fs::file_size(choice.install.executable, sizeError);
        entry.written = fs::last_write_time(choice.install.executable, timeError);
        std::lock_guard lock(cacheMutex);
        if (!sizeError && !timeError)
            cachedChoice = std::move(entry);
        else
            cachedChoice.reset();
    }
    return choice;
}

}

// Forgets the kept Blender choice.
void forgetBlenderChoice()
{
    std::lock_guard lock(cacheMutex);
    cachedChoice.reset();
}

namespace {

constexpr wchar_t kBackslash = static_cast<wchar_t>(92);
constexpr wchar_t kQuote = static_cast<wchar_t>(34);

// Quotes one argument the way the Windows C runtime reads it back.
std::wstring quoteArgument(const std::wstring& arg)
{
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) return arg;
    std::wstring out = L"\"";
    std::size_t backslashes = 0;
    for (const wchar_t c : arg) {
        if (c == kBackslash) {
            ++backslashes;
            continue;
        }
        if (c == kQuote) {
            out.append(backslashes * 2 + 1, kBackslash);
            out.push_back(kQuote);
        } else {
            out.append(backslashes, kBackslash);
            out.push_back(c);
        }
        backslashes = 0;
    }
    out.append(backslashes * 2, kBackslash);
    out.push_back(kQuote);
    return out;
}

// The system's own words for an error number.
std::string systemReason(DWORD error)
{
    return std::system_category().message(static_cast<int>(error));
}

}

// Starts a program on its own and does not wait for it.
Status startDetached(const fs::path& program, const std::vector<std::wstring>& arguments)
{
    std::wstring command = quoteArgument(program.wstring());
    for (const std::wstring& arg : arguments) command += L" " + quoteArgument(arg);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    // Breaking away from a job keeps Blender alive when the caller's job ends; some jobs forbid it, so try again without.
    DWORD flags = CREATE_NEW_PROCESS_GROUP | CREATE_BREAKAWAY_FROM_JOB;
    std::wstring buffer = command;
    BOOL ok = CreateProcessW(program.c_str(), buffer.data(), nullptr, nullptr, FALSE, flags, nullptr, nullptr, &startup, &info);
    if (!ok && GetLastError() == ERROR_ACCESS_DENIED) {
        buffer = command;
        flags = CREATE_NEW_PROCESS_GROUP;
        ok = CreateProcessW(program.c_str(), buffer.data(), nullptr, nullptr, FALSE, flags, nullptr, nullptr, &startup, &info);
    }
    if (!ok) {
        return fail(ErrorCode::BlenderFailed, "Blender could not be started: " + systemReason(GetLastError()));
    }
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    return {};
}

// Opens the last build of a project in Blender, or says what would happen for a dry run.
OpenBuildResult openBuildInBlender(const fs::path& projectFolder, const MachineSettings& settings,
                                   const std::optional<fs::path>& blender, bool dryRun, const DetachedStart& start)
{
    OpenBuildResult result;
    if (!isProjectFolder(projectFolder)) {
        result.status = fail(ErrorCode::NotAProject, "That folder does not hold a Plynth project.");
        return result;
    }
    std::error_code ec;
    fs::path file = fs::absolute(buildFolder(projectFolder) / "building.blend", ec);
    if (ec) file = buildFolder(projectFolder) / "building.blend";
    if (!fs::is_regular_file(file, ec)) {
        result.status = fail(ErrorCode::NotFound, "There is no build yet. Build the project first.");
        return result;
    }
    result.blendFile = file;

    const BlenderChoice choice = chooseBlenderOnce(blender, settings);
    if (!choice.status.ok()) {
        result.status = choice.status;
        return result;
    }
    result.blender = fs::absolute(choice.install.executable, ec);
    if (ec) result.blender = choice.install.executable;
    if (dryRun) return result;

    const DetachedStart& run = start ? start : DetachedStart(startDetached);
    result.status = run(result.blender, {file.wstring()});
    result.started = result.status.ok();
    return result;
}

}

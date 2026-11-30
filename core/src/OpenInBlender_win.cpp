#include "plynth/core/OpenInBlender.h"

#include "plynth/core/Blender.h"
#include "plynth/core/Build.h"
#include "plynth/core/ProjectFiles.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <system_error>

namespace plynth {

namespace fs = std::filesystem;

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

    const BlenderChoice choice = chooseBlender(blender, settings);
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

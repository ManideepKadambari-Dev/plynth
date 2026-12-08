#include "plynth/core/CrashReport.h"

#include "CrashReportShared.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/Settings.h"

#include <algorithm>
#include <cstdio>
#include <deque>
#include <mutex>
#include <system_error>

namespace fs = std::filesystem;

namespace plynth {

namespace {

std::mutex& logMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::deque<std::string>& logLines()
{
    static std::deque<std::string> lines;
    return lines;
}

// True when the text is a crash file name: <program>-<yyyymmdd>-<hhmmss>, maybe with a -<n> ending.
bool parseStem(const std::string& stem, std::string& program, std::string& stamp)
{
    const std::size_t dash = stem.find('-');
    if (dash == std::string::npos || dash == 0) return false;
    const std::string rest = stem.substr(dash + 1);
    if (rest.size() < 15 || rest[8] != '-') return false;
    for (std::size_t i = 0; i < 15; ++i) {
        if (i == 8) continue;
        if (rest[i] < '0' || rest[i] > '9') return false;
    }
    program = stem.substr(0, dash);
    stamp = rest;
    return true;
}

// Turns 20261208-140533 into the local time the user reads, 2026-12-08 14:05.
std::string readableWhen(const std::string& stamp)
{
    return stamp.substr(0, 4) + "-" + stamp.substr(4, 2) + "-" + stamp.substr(6, 2) + " " + stamp.substr(9, 2) +
           ":" + stamp.substr(11, 2);
}

struct CrashGroup {
    std::string stem;
    std::string program;
    std::string stamp;
};

// Every crash in the folder, newest first, whatever program made it.
std::vector<CrashGroup> crashGroups(const fs::path& folder)
{
    std::vector<CrashGroup> groups;
    std::error_code ec;
    fs::directory_iterator it(folder, ec);
    if (ec) return groups;
    for (const fs::directory_iterator end; it != end; it.increment(ec)) {
        if (ec) break;
        const fs::path& file = it->path();
        if (file.extension() != ".txt" && file.extension() != ".dmp") continue;
        CrashGroup group;
        group.stem = pathToUtf8(file.stem());
        if (!parseStem(group.stem, group.program, group.stamp)) continue;
        if (std::ranges::any_of(groups, [&](const CrashGroup& g) { return g.stem == group.stem; })) continue;
        groups.push_back(std::move(group));
    }
    std::ranges::sort(groups, [](const CrashGroup& a, const CrashGroup& b) {
        return a.stamp != b.stamp ? a.stamp > b.stamp : a.stem > b.stem;
    });
    return groups;
}

}

namespace crash_detail {

// Takes a copy of the kept log lines, oldest first. With wait false it gives up when another thread holds them,
// so a crash in the middle of keeping a line cannot hang the crash handler.
std::vector<std::string> keptLogLines(bool wait)
{
    std::unique_lock lock(logMutex(), std::defer_lock);
    if (wait)
        lock.lock();
    else if (!lock.try_lock())
        return {};
    return {logLines().begin(), logLines().end()};
}

// Deletes the oldest crash files so only the newest kMaxCrashFiles crashes stay.
void pruneCrashFiles(const fs::path& folder)
{
    const std::vector<CrashGroup> groups = crashGroups(folder);
    for (std::size_t i = static_cast<std::size_t>(kMaxCrashFiles); i < groups.size(); ++i) {
        const fs::path base = folder / pathFromUtf8(groups[i].stem);
        for (const char* ending : {".dmp", ".txt", ".seen"}) {
            fs::path file = base;
            file += ending;
            std::error_code ec;
            fs::remove(file, ec);
        }
    }
}

}

// The folder under the settings folder that holds the crash files.
fs::path crashFolder()
{
    return settingsFolder() / fs::path(std::string(kCrashFolderName));
}

// Keeps one log line, dropping the oldest when more than kCrashLogLines are kept.
void keepCrashLogLine(std::string_view line)
{
    std::lock_guard lock(logMutex());
    auto& lines = logLines();
    lines.emplace_back(line);
    while (lines.size() > kCrashLogLines) lines.pop_front();
}

// Lists the crashes of one program the user has not been told about yet, newest first.
std::vector<CrashRecord> unseenCrashes(std::string_view program)
{
    const fs::path folder = crashFolder();
    crash_detail::pruneCrashFiles(folder);
    std::vector<CrashRecord> records;
    for (const CrashGroup& group : crashGroups(folder)) {
        if (group.program != program) continue;
        const fs::path base = folder / pathFromUtf8(group.stem);
        fs::path seen = base;
        seen += ".seen";
        std::error_code ec;
        if (fs::exists(seen, ec)) continue;
        CrashRecord record;
        record.dump = base;
        record.dump += ".dmp";
        record.text = base;
        record.text += ".txt";
        if (!fs::exists(record.dump, ec)) record.dump.clear();
        if (!fs::exists(record.text, ec)) record.text.clear();
        record.program = group.program;
        record.when = readableWhen(group.stamp);
        records.push_back(std::move(record));
    }
    return records;
}

// Leaves a small marker file beside the crash files so the crash is not mentioned again.
Status markCrashSeen(const CrashRecord& record)
{
    fs::path marker = !record.text.empty() ? record.text : record.dump;
    if (marker.empty()) return fail(ErrorCode::NotFound, "The crash has no files.");
    marker.replace_extension(".seen");
    std::FILE* file = nullptr;
#ifdef _WIN32
    if (_wfopen_s(&file, marker.c_str(), L"wb") != 0) file = nullptr;
#else
    file = std::fopen(marker.c_str(), "wb");
#endif
    if (!file) return fail(ErrorCode::CannotWrite, "Could not write " + pathToUtf8(marker) + ".");
    std::fclose(file);
    return {};
}

#ifndef _WIN32
// Other platforms have no crash handler yet; old crash files are still trimmed.
void installCrashHandler(std::string_view, std::string_view)
{
    crash_detail::pruneCrashFiles(crashFolder());
}
#endif

}

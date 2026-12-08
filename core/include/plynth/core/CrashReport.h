#pragma once

#include "Status.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Issue 177. When the app or the CLI crashes it writes a minidump and its last log lines into crashFolder() as
// <program>-<yyyymmdd-hhmmss>.dmp and .txt. Nothing is sent anywhere. The newest kMaxCrashFiles are kept.
// On Windows the dump is made through dbghelp from the Windows SDK; other platforms compile an empty handler.
inline constexpr std::string_view kCrashFolderName = "crashes";
inline constexpr std::size_t kCrashLogLines = 200;
inline constexpr int kMaxCrashFiles = 10;

// settingsFolder() / kCrashFolderName.
std::filesystem::path crashFolder();

// Installs the handler for this process (unhandled exceptions, std::terminate, pure virtual calls, invalid
// parameters). program is "app" or "cli". Call once, first in main. The CLI handler also prints the file path.
void installCrashHandler(std::string_view program, std::string_view version);

// Keeps one log line for the crash file (the last kCrashLogLines). Safe from any thread.
void keepCrashLogLine(std::string_view line);

struct CrashRecord {
    std::filesystem::path dump;
    std::filesystem::path text;
    std::string program;
    std::string when; // local time, "2026-12-08 14:05"

    bool operator==(const CrashRecord&) const = default;
};

// Crash files of a program the user was not told about yet, newest first.
std::vector<CrashRecord> unseenCrashes(std::string_view program);

// Marks a crash as told, so the next start does not mention it again.
Status markCrashSeen(const CrashRecord& record);

}

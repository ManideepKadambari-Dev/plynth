#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace plynth::crash_detail {

// A copy of the kept log lines, oldest first. With wait false it returns nothing when the lines are busy.
std::vector<std::string> keptLogLines(bool wait);

// Deletes the oldest crash files in the folder so only the newest kMaxCrashFiles crashes stay.
void pruneCrashFiles(const std::filesystem::path& folder);

}

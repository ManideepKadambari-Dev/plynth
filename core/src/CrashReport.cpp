#include "plynth/core/CrashReport.h"

#include "plynth/core/Settings.h"

namespace plynth {

// The folder under the settings folder that holds the crash files.
std::filesystem::path crashFolder()
{
    return settingsFolder() / std::filesystem::path(std::string(kCrashFolderName));
}

// Installs nothing yet; the handler comes with the crash file work.
void installCrashHandler(std::string_view, std::string_view)
{
}

// Keeps nothing yet; the line store comes with the crash file work.
void keepCrashLogLine(std::string_view)
{
}

// Finds no crash files yet; the search comes with the crash file work.
std::vector<CrashRecord> unseenCrashes(std::string_view)
{
    return {};
}

// Marks nothing yet; the marking comes with the crash file work.
Status markCrashSeen(const CrashRecord&)
{
    return {};
}

}

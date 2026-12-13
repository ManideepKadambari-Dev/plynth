#pragma once

#include "plynth/core/BlenderJob.h"
#include "plynth/core/ProjectFiles.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace plynth::inboxmarker {

// The small note kept beside an inbox entry that was imported but could not be moved out of the inbox.
inline std::filesystem::path markerFor(const std::filesystem::path& entry)
{
    std::filesystem::path marker = entry;
    marker += ".imported";
    return marker;
}

// Writes the note, so the next scan does not import the entry again.
inline void markImported(const std::filesystem::path& entry, const std::string& id)
{
    std::ofstream(markerFor(entry), std::ios::binary | std::ios::trunc) << id << "\n";
}

// True when the entry has a note that is newer than the entry itself.
inline bool alreadyImported(const std::filesystem::path& entry)
{
    std::error_code ec;
    const auto marker = std::filesystem::last_write_time(markerFor(entry), ec);
    if (ec) return false;
    const auto changed = std::filesystem::last_write_time(entry, ec);
    return !ec && marker >= changed;
}

// The warning that says an imported entry is still in the inbox.
inline BlenderWarning notMovedWarning(const std::filesystem::path& entry, const std::string& id)
{
    return BlenderWarning{"inbox_not_moved",
                          "Imported as " + id + ", but " + pathToUtf8(entry.filename()) +
                              " could not be moved out of the inbox. It is marked so it is not imported again; move or delete it by hand."};
}

}

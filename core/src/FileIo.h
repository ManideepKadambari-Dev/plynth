#pragma once

#include "plynth/core/Status.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace plynth::fileio {

// Writes text to a new temporary file next to path. The name holds the process, the thread and a counter, so
// two writers of the same file never share a temporary. The bytes are flushed to the disk before it returns.
// On success tmp receives the path.
Status writeTemp(const std::filesystem::path& path, std::string_view text, std::filesystem::path& tmp);

// Renames tmp over target. It is tried many times over about half a second, because another program (such as
// the app reading the file) may hold it open for a moment. The temporary file is removed when it gives up.
// On Windows the move is written through to the disk before it returns.
Status renameOver(const std::filesystem::path& tmp, const std::filesystem::path& target);

// Writes text to a temporary file next to the target and renames it over the target.
Status writeAtomic(const std::filesystem::path& path, std::string_view text);

}

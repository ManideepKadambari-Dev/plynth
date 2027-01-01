#pragma once

#include <filesystem>
#include <system_error>

namespace plynth {

// Puts a copy of a file at a path, and never a hard link: a link would let a later write to the copy change the original,
// which for a library file is the owner's own data. A copy that is already there (same size and write time, and not a hard
// link) is left alone. Anything else at the path, including a link an older version made, is deleted first and then
// replaced by a new file, so the original is never written. Returns false when the copy could not be made.
inline bool copyFreshFile(const std::filesystem::path& from, const std::filesystem::path& to, bool* wrote = nullptr)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    if (fs::is_regular_file(to, ec)) {
        const auto links = fs::hard_link_count(to, ec);
        if (!ec && links == 1 && fs::file_size(to, ec) == fs::file_size(from, ec) &&
            fs::last_write_time(to, ec) == fs::last_write_time(from, ec)) {
            return true;
        }
        ec.clear();
    }
    fs::remove(to, ec);
    ec.clear();
    fs::copy_file(from, to, fs::copy_options::none, ec);
    if (ec) return false;
    fs::last_write_time(to, fs::last_write_time(from, ec), ec);
    if (wrote) *wrote = true;
    return true;
}

}

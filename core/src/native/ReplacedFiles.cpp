#include "ReplacedFiles.h"

#include "plynth/core/ProjectFiles.h"

#include <string>
#include <system_error>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// Moves a file or folder, copying when a rename is not possible.
bool moveOrCopy(const fs::path& from, const fs::path& to)
{
    std::error_code ec;
    fs::rename(from, to, ec);
    if (!ec) return true;
    ec.clear();
    fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    if (ec) return false;
    fs::remove_all(from, ec);
    return true;
}

}

ReplacedFiles::ReplacedFiles(fs::path aside) : aside_(std::move(aside)) {}

ReplacedFiles::~ReplacedFiles()
{
    restore();
}

bool ReplacedFiles::take(const fs::path& path)
{
    std::error_code ec;
    if (path.empty() || !fs::exists(fs::symlink_status(path, ec))) return true;
    fs::create_directories(aside_, ec);
    const fs::path kept = aside_ / pathFromUtf8(std::to_string(taken_.size()) + "_" + pathToUtf8(path.filename()));
    ec.clear();
    fs::rename(path, kept, ec);
    if (ec) {
        // Leaves no empty folder behind; one that holds files stays.
        fs::remove(aside_, ec);
        return false;
    }
    taken_.emplace_back(path, kept);
    return true;
}

bool ReplacedFiles::place(const fs::path& from, const fs::path& to)
{
    std::error_code ec;
    if (fs::is_directory(from, ec) && fs::is_directory(to, ec)) {
        std::vector<fs::path> entries;
        for (fs::directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) entries.push_back(it->path());
        if (ec) return false;
        for (const fs::path& entry : entries) {
            if (!place(entry, to / entry.filename())) return false;
        }
        fs::remove_all(from, ec);
        return true;
    }
    if (!take(to)) return false;
    placed_.push_back(to);
    return moveOrCopy(from, to);
}

void ReplacedFiles::restore()
{
    if (taken_.empty() && placed_.empty()) return;
    std::error_code ec;
    for (auto it = placed_.rbegin(); it != placed_.rend(); ++it) fs::remove_all(*it, ec);
    bool all = true;
    for (auto it = taken_.rbegin(); it != taken_.rend(); ++it) {
        fs::remove_all(it->first, ec);
        all = moveOrCopy(it->second, it->first) && all;
    }
    taken_.clear();
    placed_.clear();
    // A file that could not go back stays in the folder, so it is never lost.
    if (all) fs::remove_all(aside_, ec);
}

void ReplacedFiles::discard()
{
    std::error_code ec;
    taken_.clear();
    placed_.clear();
    fs::remove_all(aside_, ec);
}

}

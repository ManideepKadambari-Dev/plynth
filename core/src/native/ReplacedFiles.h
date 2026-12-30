#pragma once

#include <filesystem>
#include <utility>
#include <vector>

namespace plynth {

// The files of the last export while a new export replaces them. take moves a file or folder aside instead of deleting
// it, place moves a new one in, and restore takes the new ones out again and puts the old ones back, so an export that
// fails halfway leaves the last good export as it was. discard deletes what was put aside once the new export stands.
class ReplacedFiles {
public:
    // aside is the folder the old files wait in, on the same drive as the export.
    explicit ReplacedFiles(std::filesystem::path aside);
    ~ReplacedFiles();
    ReplacedFiles(const ReplacedFiles&) = delete;
    ReplacedFiles& operator=(const ReplacedFiles&) = delete;

    // Moves a file or folder out of the way. True when it is gone from its place, or was not there.
    bool take(const std::filesystem::path& path);
    // Moves a new file or folder into place, after taking what is there. A folder that meets a folder is added to it file
    // by file, so what else the old folder holds stays. False when a step failed.
    bool place(const std::filesystem::path& from, const std::filesystem::path& to);
    // Removes what was placed and puts the old files back.
    void restore();
    // Deletes the old files for good.
    void discard();

private:
    std::filesystem::path aside_;
    std::vector<std::pair<std::filesystem::path, std::filesystem::path>> taken_; // where a file was, where it waits
    std::vector<std::filesystem::path> placed_;
};

}

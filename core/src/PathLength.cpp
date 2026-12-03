#include "plynth/core/PathLength.h"

#include "plynth/core/BuildJob.h"
#include "plynth/core/Export.h"
#include "plynth/core/ExportJob.h"

#include <algorithm>
#include <string_view>
#include <system_error>

namespace plynth {

namespace {

namespace fs = std::filesystem;

constexpr std::size_t kImageExtension = 5;   // ".jpeg", the longest the textures use
constexpr std::size_t kNeutralImageName = 28; // "Wall_Outside_base_color.png" and its kind, never cut
constexpr std::size_t kBlendName = 14;        // "building.blend"
constexpr std::size_t kWorkFile = 64;         // "export_work/<job id>/<file>", the job files of an export

// The characters of "<folder>/<stem>" with the stem cut as far as it goes and the longest extension.
std::size_t cutImage(std::string_view folder)
{
    return 1 + folder.size() + 1 + std::max(kShortestGeneratedStem + kImageExtension, kNeutralImageName);
}

}

// How many characters a path takes, as the file calls count them.
std::size_t pathLength(const fs::path& path)
{
    std::error_code ec;
    fs::path full = fs::absolute(path, ec);
    if (ec) full = path;
    return full.native().size();
}

// The longest name below the build folder, with the separator in front.
std::size_t longestBuildTail()
{
    const std::size_t blend = 1 + kBlendName;
    return std::max({blend, cutImage(kBuildTexturesFolder), cutImage(kBuildPreviewTexturesFolder)});
}

// The longest name below an export's staging folder, with the separator in front.
std::size_t longestExportTail(const std::vector<std::string>& groupFiles)
{
    std::size_t tail = cutImage(kExportTexturesFolder);
    for (const std::string& file : groupFiles) tail = std::max(tail, 1 + file.size());
    return tail;
}

// Refuses a folder whose longest write would pass the limit.
Status checkWritePath(const fs::path& folder, std::size_t tail, const std::string& what)
{
    const std::size_t longest = pathLength(folder) + tail;
    if (longest <= kMaxWritePath) return {};
    const std::string shown = folder.generic_string();
    return fail(ErrorCode::PathTooLong,
                "The folder " + shown + " is too deep for the " + what + ": its longest file would have a path of " +
                    std::to_string(longest) + " characters and Windows allows " + std::to_string(kMaxWritePath + 1) +
                    ". Move the project to a shorter folder.");
}

// Checks the build folder of a project.
Status checkBuildPaths(const fs::path& projectFolder)
{
    return checkWritePath(projectFolder / fs::path(std::string(kBuildFolderName)), longestBuildTail(), "build");
}

// Checks the staging and work folders of an export.
Status checkExportPaths(const fs::path& projectFolder, const fs::path& exportFolder,
                        const std::vector<std::string>& groupFiles)
{
    Status status = checkWritePath(exportFolder / fs::path(std::string(kExportStagingFolder)),
                                   longestExportTail(groupFiles), "export");
    if (!status.ok()) return status;
    const fs::path work = projectFolder / fs::path(std::string(kBuildFolderName)) / fs::path(std::string(kExportWorkFolder));
    return checkWritePath(work, 1 + kWorkFile, "export");
}

}

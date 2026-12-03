#pragma once

#include "plynth/core/Status.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace plynth {

// Windows cannot write a file whose full path is 260 characters or more (the last character is the end mark).
inline constexpr std::size_t kMaxWritePath = 259;

// The shortest name stem the Blender side cuts a generated image name down to. Shorter than this and the name is
// never cut, so the folder itself has to be shorter.
inline constexpr std::size_t kShortestGeneratedStem = 31;

// How many characters a path takes, as the file calls count them. The path is made absolute first.
std::size_t pathLength(const std::filesystem::path& path);

// The longest name below the build folder that a build writes once its image names are cut as far as they go,
// counted from the build folder, with the separator in front.
std::size_t longestBuildTail();

// The same for an export below its staging folder: the textures and the longest group file name given.
std::size_t longestExportTail(const std::vector<std::string>& groupFiles);

// Refuses with path_too_long when folder plus tail passes kMaxWritePath. The message names the folder, the longest
// path and the limit. Ok otherwise. what says what is being written, for example "build".
Status checkWritePath(const std::filesystem::path& folder, std::size_t tail, const std::string& what);

// Checks the build folder of a project before a build starts.
Status checkBuildPaths(const std::filesystem::path& projectFolder);

// Checks the staging folder and the work folder of an export before it starts.
Status checkExportPaths(const std::filesystem::path& projectFolder, const std::filesystem::path& exportFolder,
                        const std::vector<std::string>& groupFiles);

}

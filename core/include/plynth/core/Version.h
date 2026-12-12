#pragma once

#include <string_view>

namespace plynth {

// Returns the Plynth version, for example "0.0.1". It comes from the version set in the root CMakeLists.txt.
std::string_view version();

// The release channel shown beside the version in the About page, the release title, the release notes and the
// README, for example "0.5.5 alpha" (owner, 0.5.5). The version itself stays three plain numbers, because the updater
// compares versions; the channel is never part of it, of a file name or of a tag.
inline constexpr std::string_view kReleaseChannel = "alpha";

}

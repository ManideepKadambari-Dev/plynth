#pragma once

#include "plynth/core/Export.h"

#include <filesystem>
#include <string>

namespace plynth {

// What an export is made of besides its request and the build file: where it goes, the project's saved export options (its
// groups and the license switch among them), what the last build says of itself, and what the library's catalogs say of the
// assets and materials the build uses (the class, tile size and license of a material, the lights of a lamp asset). When any
// of it changes, the last export is not kept.
std::string exportStampExtras(const ExportRequest& request, const std::filesystem::path& exportDir);

// The names, sizes and write times of every file a plain export's report names, the report itself included. An export
// whose files were changed, moved or deleted since is made again.
std::string exportedFilesMark(const ExportReport& report);

// Says whether two files hold the same bytes.
bool sameBytes(const std::filesystem::path& a, const std::filesystem::path& b);

}

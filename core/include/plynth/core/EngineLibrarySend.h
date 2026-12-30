#pragma once

#include "EngineLibrary.h"

#include <filesystem>
#include <string>
#include <vector>

namespace plynth {

// The cache of exports in <library>/cache. Never touched by a send; only this clean step removes from it.
struct LibraryCacheClean {
    Status status;
    int removed = 0;                        // cached exports whose item is gone or whose key no longer matches
    int kept = 0;
    long long bytes = 0;                    // the size of what was removed (or would be, with dryRun)
    std::vector<std::string> folders;       // the removed folders, absolute
};

// Removes the cached exports that nothing can use any more: the library item is gone, or its content key now
// differs from the one the folder was made for. With dryRun nothing is removed. Never touches anything else.
LibraryCacheClean cleanLibraryCache(const LibraryPaths& library, const ExportShaping& shaping, const ExportBudget& budget,
                                    bool dryRun);

// The same for a library that several engines share: an export is kept when it fits the shaping of any one of them.
LibraryCacheClean cleanLibraryCache(const LibraryPaths& library, const std::vector<ExportShaping>& shapings,
                                    const ExportBudget& budget, bool dryRun);

}

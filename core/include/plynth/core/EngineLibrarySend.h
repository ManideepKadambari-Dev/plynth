#pragma once

#include "EngineLibrary.h"

#include <filesystem>
#include <string>
#include <vector>

namespace plynth {

// Issue 168. What a link needs to put the shared library next to a building: the exports of every library asset
// and library material the building uses, and the library manifest (EngineLibrary.h) listing them with every
// texture of the building once by content hash.

// The library items a building uses. Materials come from the entries of the building's materials file that name a
// catalog material the library has. Assets come from "parts" of the export report (output of the worker,
// either at the top or under "output"): {"assets": [{"asset", "variant", "hidden_parts", "materials"}]}. Both
// files may be missing or empty. Sorted by kind, id and variant, no repeats.
std::vector<LibraryWanted> libraryWantedFromFiles(const LibraryPaths& library, const std::filesystem::path& materialsFile,
                                                  const std::filesystem::path& reportFile);

struct LibrarySendRequest {
    LibraryExportRequest exports;           // everything but wanted, which libraryWantedFromFiles fills
    std::filesystem::path sourceFolder;     // the link's output folder; the manifest is written into it
    std::filesystem::path materialsFile;    // the building's materials file; empty when it has none
    std::filesystem::path reportFile;       // the export report; empty when it has none
    std::string stem;                       // the manifest is <stem>_library.json
};

struct LibrarySendOutcome {
    Status status;
    std::string manifestName;               // empty when the building uses nothing from the library and has no textures
    int made = 0;
    int reused = 0;
    std::vector<BlenderWarning> warnings;
    std::vector<LibraryExport> exports;
    std::vector<LibraryTexture> textures;
};

// Makes sure every wanted entry is exported and cached, adds the "library" reference and "texture_hashes" to the
// entries of the building's materials file, hashes every texture, and writes the manifest. Blocks.
LibrarySendOutcome sendLibrary(const LibrarySendRequest& request,
                               const std::function<void(const BlenderProgress&)>& onProgress = {},
                               std::stop_token stop = {});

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

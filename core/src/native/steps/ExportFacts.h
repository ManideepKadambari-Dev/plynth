#pragma once

#include <cstddef>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace plynth::nativeexport {

// What the export steps note for the export report, and what they leave for runExport to clean up.
struct ExportFacts {
    bool write = true;                        // false for a run that only checks
    std::set<std::string> lightmapped;        // the names of the meshes that got a lightmap UV map
    std::set<std::string> lightmapFiles;      // the kept unwraps this export used, by file name
    long long culledProps = 0;                // props that got a distance beyond which they are not drawn
    // The objects each written file holds, as indices into the scene's instances, by the file's name.
    std::map<std::string, std::vector<std::size_t>> fileInstances;
    // Files of the last link export that this one no longer uses. They go only once the new export is in place.
    std::vector<std::filesystem::path> stale;
};

}

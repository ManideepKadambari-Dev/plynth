#pragma once

#include "BlenderJob.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// Rebuilding only the floors that changed.
//
// Every build records what it was made from: one fingerprint for each floor's part of the job, and one for
// everything the floors share (settings, slots, materials with the size and time of their image files,
// the Blender version and the format below). The next build compares them. When the shared part is the same,
// the floors are the same set in the same order and only some of them differ, the job names those floors
// ("partial") and the worker opens the last building.blend and makes only them again. Anything else builds
// everything, and so does a partial build the worker refuses or that fails: runBuild then runs the build of
// everything at once.
//
// A job that uses catalog assets, generators, a site, furniture, set dressing or light strips always builds
// everything: those share data between floors that the worker does not track.

inline constexpr std::string_view kBuildPrintsFileName = "build-prints.json";
inline constexpr std::string_view kBuildPrintsFormat = "plynth-build-prints";
// Raised whenever the worker's way of building a floor changes, so old prints never match.
inline constexpr int kBuildPrintsVersion = 1;
inline constexpr std::string_view kPartialStateFileName = "partial-state.json";
// The worker's code for a refused partial build.
inline constexpr std::string_view kPartialRefusedCode = "partial_refused";

struct BuildPrints {
    std::string shared;                                       // 16 hex digits
    std::vector<std::pair<std::string, std::string>> floors;  // floor id and 16 hex digits, in job order
    std::string jobId;                                        // the build that left them
    std::string blenderVersion;

    bool operator==(const BuildPrints&) const = default;
};

// The prints of a build job (the envelope makeBuildJob returns). The job's own id, its result file and the
// plan copy are left out of the shared part, since the floors carry everything the plan gives the worker.
BuildPrints buildPrintsOf(const Json& job, std::string_view blenderVersion);

// What the next build does.
struct PartialDecision {
    bool partial = false;
    std::vector<std::string> floors; // the floors to rebuild, in job order; empty unless partial
    std::string reason;              // why everything is built; empty when partial
};

// Compares the prints of the job with the ones the last build left. The caller says whether that build's files
// are all there and match (the blend file, the worker's state file, materials.json and the FBX when one is made)
// and whether the user asked for everything. job is the envelope makeBuildJob returns.
PartialDecision decidePartialBuild(const Json& job, const BuildPrints& now, const std::optional<BuildPrints>& before,
                                   bool earlierFilesFound, bool forceFull);

// Adds the "partial" part to the job: the floors to rebuild and the id of the build to start from.
void addPartialToJob(Json& job, const PartialDecision& decision, std::string_view previousJob);

// projectBuildFolder / kBuildPrintsFileName. Atomic write; false when it could not be written.
bool writeBuildPrints(const std::filesystem::path& buildFolder, const BuildPrints& prints);

// The prints the last build left, or nothing when the file is missing, unreadable or of another version.
std::optional<BuildPrints> readBuildPrints(const std::filesystem::path& buildFolder);

// Removes the prints, so the next build builds everything. Used before a build starts to write files.
void removeBuildPrints(const std::filesystem::path& buildFolder);

// True when the build folder holds the files a partial build starts from: building.blend, the worker's state
// file, and materials.json plus building.fbx when the job writes an FBX.
bool partialStartFilesExist(const std::filesystem::path& buildFolder, bool writesFbx);

}

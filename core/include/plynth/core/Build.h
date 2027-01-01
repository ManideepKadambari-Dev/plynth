#pragma once

#include "Blender.h"
#include "BuildJob.h"
#include "EditSession.h"
#include "Geometry.h"
#include "Library.h"
#include "Project.h"
#include "Status.h"
#include "catalog/AssetCatalog.h"
#include "catalog/MaterialCatalog.h"

#include <nlohmann/json.hpp>

#include <array>
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// Building a project (DESIGN.md section 7.13): one call that the app's Build button and "plynth build" both
// use. It writes into the project's build/ folder (DESIGN.md section 5), which can always be deleted:
//   build/building.glb     the whole building, what the 3D view loads and what the export reads
//   build/meshes/          the bigger library meshes building.glb names, written once each and kept between builds
//   build/build.json       the report of the last build, schema/build-report.schema.json
//   build/built-plan.json  the plan and fingerprint of the last successful build, for the export checks
//   build/build.lock       while a build or an export runs (an export reads building.glb, so the two never
//                          run at the same time)
//   build/progress.json    while a build or an export runs, how far it has come (JobProgress.h)
// Nothing in the project's plan or settings is changed. The build runs inside Plynth and needs no Blender, except
// to convert a library asset that is a .blend file, once.

inline constexpr std::string_view kBuildReportFileName = "build.json";
inline constexpr std::string_view kBuiltPlanFileName = "built-plan.json";
inline constexpr std::string_view kBuildLockFileName = "build.lock";
// Written by requestCancel; a running build or export stops when it appears (BuildLockFiles.h).
inline constexpr std::string_view kBuildCancelFileName = "cancel.request";
inline constexpr std::string_view kBuildReportFormat = "plynth-build-report";
inline constexpr int kBuildReportVersion = 1;

// How long a build may run before it is stopped, and after which a lock file left behind counts as stale.
inline constexpr std::chrono::seconds kBuildTimeout{1800};

// projectFolder / kBuildFolderName.
std::filesystem::path buildFolder(const std::filesystem::path& projectFolder);

// A short text that changes whenever the plan or the project settings change: 16 hex digits of a 64 bit
// FNV-1a hash of planToJson and settingsToJson. The report keeps it, so the app can say the plan changed
// since the last build. The export mode does not count: the settings are hashed with it set to single, so
// fingerprints of single projects stay what they were and switching the mode never makes a build out of date.
std::string planFingerprint(const Project& project);

// A BuildAssetSource that asks the catalog. The catalog must outlive it.
BuildAssetSource buildAssetSourceFor(const AssetCatalog& catalog);

// A BuildMaterialSource that asks the catalog and reads each material's info.json once. The catalog must
// outlive it.
BuildMaterialSource buildMaterialSourceFor(const MaterialCatalog& catalog);

// Where on the plan a problem's object is, for the marker the app draws: a point's position, the middle of a
// wall's curve, an opening's centre, a room's label point, an item's centre, a stair's bottom step (x, y), a
// roof section entry's anchor, a canopy's middle (the middle of its outline's area, or its first corner when
// that lies outside it), and for floor_overhang (object the upper floor) the middle of the widest piece of the
// overhang. Plan coordinates. Empty when the problem has no object or the object is not
// in the plan.
std::optional<Vec2> problemPosition(const Plan& plan, const BuildProblem& problem);

struct BuildRequest {
    std::filesystem::path projectFolder;  // must exist; the plan is taken from project, not from the folder
    Project project;                      // the app passes what it has in memory, saved or not
    std::optional<LibraryPaths> library;  // empty: no library, items are left out (no_library)
    BlenderInstall blender;               // only for converting a library asset saved as .blend; empty is fine
    BuildSettings settings;
};

enum class BuildStage {
    Preparing, // "preparing": checks, the build plan and the job
    Building,  // "building": the steps run; step, index and count come from them
    Finishing, // "finishing": reading the result and writing build.json
    Done,      // "done"
};

std::string_view buildStageName(BuildStage stage);

struct BuildProgress {
    BuildStage stage = BuildStage::Preparing;
    BlenderProgress blender; // filled during the Blender stage
};

// The report of one build. Also the CLI's result and build/build.json (buildReportToJson).
struct BuildReport {
    // Ok when the worker finished, even with problems. InvalidValue from checkBuildable, NotFound when the
    // project folder does not exist, InUse when another build holds the lock, BlenderNotFound, BlenderFailed
    // (the worker's message, with the log file named), Cancelled, CannotWrite.
    Status status;
    std::string errorCode;         // the worker's error code when it gave one, for example "save_failed"
    std::string jobId;             // "build-3f9a07c1"
    SessionTime startedAt{};
    long long elapsedMs = 0;
    std::string planFingerprint;
    std::filesystem::path glbFile;   // build/building.glb, absolute; empty when the build failed
    long long objects = 0;
    long long triangles = 0;
    BuildCounts counts;
    std::vector<BuildStepTime> steps; // "check" from core first, then the steps in order
    // Core's problems (makeBuildPlan), then the steps', each list in its own order.
    std::vector<BuildProblem> problems;
    int errorCount() const;
    int warningCount() const;
};

// Builds a project: checkBuildable, takes build/build.lock (InUse while another build holds a lock that is
// younger than kBuildTimeout and whose process still runs; a stale lock is taken over), makeBuildPlan with the
// library's catalogs, the native steps (native/NativeBuild.h) and build/building.glb (GlbWriter.h, textures not
// embedded, written through a temporary file and a rename), then build/build.json, and removes the lock, also after
// a failure. steps holds "check" from core first, then each native step, then "write_glb". A report is written for
// every build that got past the lock, failed or not. Blocks; the app runs it on a worker thread and passes stop for
// its Cancel button.
BuildReport runBuild(const BuildRequest& request, const std::function<void(const BuildProgress&)>& onProgress = {},
                     std::stop_token stop = {});

// Asks the build or the export running on a project, in this process or another, to stop: writes
// build/cancel.request, which the running job watches. False, writing nothing, when no live lock says one runs.
// The app's Cancel button, "plynth build cancel" and "plynth export cancel" all end up here or at the job's
// own stop token.
bool requestCancel(const std::filesystem::path& projectFolder);

// The report in the form of schema/build-report.schema.json. Paths are absolute, UTF-8, forward slashes.
Json buildReportToJson(const BuildReport& report);

struct BuildReportRead {
    Status status; // NotFound when there is no build.json, BadFile when it is not a valid report
    BuildReport report;
};

// Reads projectFolder/build/build.json, for the app when it opens a project. A report written before milestone
// 9 has no materials count and no materials_file; they read as 0 and empty. One written before milestone 10
// has no collision count; it reads as 0. So does a missing generators count. One of a build made with Blender, before
// 0.7.0, names no GLB file: glbFile is empty although the status is ok, and the project must be built again.
BuildReportRead readBuildReport(const std::filesystem::path& projectFolder);

// build/materials.json, schema/build-materials.schema.json: for each Blender material of the built surfaces
// (one per slot, MaterialSlots.h), the images of its channels, and for each built object the material of each
// of its slots in order. The 3D preview replaces the materials the FBX loader made with these, matched by the
// base color image path. Several slots may share one catalog material and so one base color path; their
// entries then have the same maps, and the first one found is used. The export (Export.h) reads this file to
// name the textures it copies and for the tile size each material was built with, so the modular kit's UVs
// match the building's after the library changes.
inline constexpr std::string_view kBuildMaterialsFormat = "plynth-build-materials";
inline constexpr int kBuildMaterialsVersion = 1;

enum class AlphaMode {
    Opaque, // "opaque"
    Blend,  // "blend": the opacity map is used
};

struct BuiltMaterial {
    std::string name;                 // the Blender and FBX material name: the slot name, for example "Living_Floor"
    std::string material;             // the catalog id; empty for a neutral look
    std::string surface;              // the neutral surface name (for example "Glass"); empty for a catalog one
    std::filesystem::path baseColor;  // absolute
    std::filesystem::path normal;
    std::filesystem::path roughness;
    std::filesystem::path metallic;
    std::filesystem::path opacity;    // empty when opaque
    std::filesystem::path occlusion;  // empty when there is none
    AlphaMode alphaMode = AlphaMode::Opaque;
    std::string asset;                // the asset id for a material of furniture; empty for a built surface
    // For a material of furniture: its name in the asset's own blend file, number suffix and all ("flowerBox.001"),
    // which names its slot. Empty in files written before 0.6.1; then the name without its number is used.
    std::string sourceName;
    std::optional<TileSize> tileSize; // what the build divided a catalog material's UVs by (tile_size in the file);
                                      // empty for a neutral look, for furniture and when the file has none
    // The catalog material's texture placement the build applied (uv_offset and uv_rotation in the file); empty
    // when it has none.
    std::optional<std::array<double, 2>> uvOffset;
    std::optional<double> uvRotation;
    // The glow of the light strip look, linear colour and Blender emission strength; empty for others.
    std::optional<std::array<double, 3>> emissionColour;
    double emissionStrength = 0.0;
    // Issue 290: the glow of a lamp asset's bulb, whose emissionStrength is in nits and follows the light scale of the
    // engine's level as its lights do. Only the library export sets it.
    bool glowFollowsLights = false;
    // Issue 167: the extra channels of the material (MaterialMaps.h), absolute, from "maps" of the file, and the
    // numbers that go with them from the entry's "surface_values" ("surface" there is the neutral surface name). Empty when it has none.
    std::map<MapChannel, std::filesystem::path> extraMaps;
    MaterialSurface surfaceValues; // not "surface": that is the neutral surface name above
    // Issues 185 and 191: the material is glass, by its plynth_glass mark or its transmission, never by name. The
    // file's "glass": true, written only when true.
    bool glass = false;
    // For a material of an asset: what its model file said about its sides and alpha (AssetInfo.h source). The
    // file's "two_sided", "alpha_source" ("alpha_mode" there says whether there is an opacity map) and "alpha_cutoff",
    // each written only when set.
    SourceSurface source;

    bool operator==(const BuiltMaterial&) const = default;
};

struct BuiltObjectSlots {
    std::string object;              // the Blender and FBX object name, for example "f1_Walls"
    std::vector<std::string> slotNames; // BuiltMaterial names in slot order

    bool operator==(const BuiltObjectSlots&) const = default;
};

struct BuiltMaterialsRead {
    Status status; // NotFound when there is no materials.json, BadFile when it is not valid
    std::vector<BuiltMaterial> materials;
    std::vector<BuiltObjectSlots> objects;
};

// Reads projectFolder/build/materials.json.
BuiltMaterialsRead readBuiltMaterials(const std::filesystem::path& projectFolder);

}

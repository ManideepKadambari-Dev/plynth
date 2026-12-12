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
// A job that uses catalog assets, generators, a site, furniture or light strips always builds
// everything: those share data between floors that the worker does not track.

inline constexpr std::string_view kBuildPrintsFileName = "build-prints.json";
inline constexpr std::string_view kBuildPrintsFormat = "plynth-build-prints";
// Raised whenever the layout of the prints changes, so old prints never match. The worker's own code is part of the
// shared print (workerCodeHash), so a change to a worker script needs no raise.
// 2: 0.5.0 shell triangulation (issue 188).
// 3: 0.5.6 the worker code hash joins the shared print.
inline constexpr int kBuildPrintsVersion = 3;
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
// workerCode (workerCodeHash) is part of the shared print, so a changed worker script builds everything again.
BuildPrints buildPrintsOf(const Json& job, std::string_view blenderVersion, std::string_view workerCode = {});

// 16 hex digits over the names and bytes of every Python file of the worker's script folder (blenderScriptsFolder),
// leaving out its tests and experiments. Empty when the folder is empty or cannot be read. Like the export's
// reuse_rules.code_hash: output kept from other worker code is never taken for this code's.
std::string workerCodeHash(const std::filesystem::path& scriptsFolder);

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

// Keeping work that is already done (issue 170).
//
// A build whose prints, inputs and settings equal the last build's, and whose files are all still there with the
// size and write time the last build left, is kept: no Blender run. An export whose job and building.blend equal the
// last export's, with its files still there, is kept the same way. Both are switched off by reuse = false.

inline constexpr std::string_view kBuildFilesFileName = "build-files.json";
inline constexpr std::string_view kBuildFilesFormat = "plynth-build-files";
inline constexpr std::string_view kExportPrintsFileName = "export-prints.json";
inline constexpr std::string_view kExportPrintsFormat = "plynth-export-prints";
// Raised whenever the layout of the kept records changes, so older builds and exports are made again. A change to a
// worker script needs no raise: the worker code hash is part of the build's shared print and of the export's job print.
// 2: 0.5.0 export cuts, weight and glass (issues 182, 185) and shell triangulation (issue 188).
// 3: 0.5.6 the worker code hash joins the prints.
inline constexpr int kKeptVersion = 3;

// A file's name below a folder (forward slashes) with its size and write time.
struct FileStamp {
    std::string name;
    long long size = 0;
    long long time = 0;

    bool operator==(const FileStamp&) const = default;
};

// The stamps of the named files and of every file below the named folders, in name order. A missing name is left out.
std::vector<FileStamp> stampFiles(const std::filesystem::path& root, const std::vector<std::string>& files,
                                  const std::vector<std::string>& folders);

// True when the list is not empty and every file is there with the same size and write time.
bool stampsHold(const std::filesystem::path& root, const std::vector<FileStamp>& stamps);

// A fingerprint of the content of a file, 16 hex digits; empty when it cannot be read.
std::string fileContentPrint(const std::filesystem::path& file);

// The stamps of every library file a build job names: each absolute path that is a file, and for a .blend file the
// files beside it (its textures). Hex of that list; changes when any of those files changes.
std::string jobInputsPrint(const Json& params);

// What the last build kept beside its prints: the job that made the files, the inputs they came from and the files.
struct BuildFilesRecord {
    std::string jobId;
    std::string inputs;
    std::vector<FileStamp> files;
};

// Writes projectBuildFolder / kBuildFilesFileName. Atomic; false when it could not be written.
bool writeBuildFiles(const std::filesystem::path& buildFolder, const BuildFilesRecord& record);

// The record the last build left, or nothing when it is missing, unreadable or of another version.
std::optional<BuildFilesRecord> readBuildFiles(const std::filesystem::path& buildFolder);

// Removes the record, for a build that is about to write files.
void removeBuildFiles(const std::filesystem::path& buildFolder);

// True when the last build can stand for this one: equal prints (the same Blender is part of them), the record
// belongs to the build that left the prints, the inputs match and every file is present and unchanged.
bool canKeepBuild(const BuildPrints& now, const std::optional<BuildPrints>& before, std::string_view inputsNow,
                  const std::optional<BuildFilesRecord>& record, const std::filesystem::path& buildFolder);

// What the last export kept: the job (ids removed), building.blend and the files it wrote.
struct ExportPrints {
    std::string job;      // 16 hex digits of the job without its ids, plus the settings core adds
    long long blendSize = 0;
    long long blendTime = 0;
    std::string blendHash;
    std::vector<FileStamp> files; // below the export folder
};

// The print of a job: the job without job_id and result_file, and extra, as one text. 16 hex digits.
std::string exportJobPrint(const Json& job, const Json& extra);

// Writes folder / kExportPrintsFileName. Atomic; false when it could not be written.
bool writeExportPrints(const std::filesystem::path& folder, const ExportPrints& prints);

// The prints the last export left in the folder, or nothing.
std::optional<ExportPrints> readExportPrints(const std::filesystem::path& folder);

// Removes the prints, for an export that is about to replace files.
void removeExportPrints(const std::filesystem::path& folder);

// Takes the present stamp of one file of the export folder into the prints, for a file that a send changes after
// the export (the materials file gets its library references). False when there are no prints or the file is not
// in them.
bool refreshExportPrintFile(const std::filesystem::path& folder, const std::string& name);

// ExportPrints of the files now in an export folder (every file below it except the report, the prints and the
// staging folder) and of the blend file.
ExportPrints exportPrintsNow(std::string job, const std::filesystem::path& blendFile, const std::filesystem::path& folder);

// True when the last export can stand for this one: the same job, the same building.blend (the same size and write
// time, or the same content) and every file there as left.
bool canKeepExport(std::string_view jobPrint, const std::filesystem::path& blendFile, const std::optional<ExportPrints>& before,
                   const std::filesystem::path& folder);

}

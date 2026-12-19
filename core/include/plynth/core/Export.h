#pragma once

#include "Blender.h"
#include "EditSession.h"
#include "ExportBudgetReport.h"
#include "ExportGroups.h"
#include "ExportJob.h"
#include "Library.h"
#include "Project.h"
#include "Status.h"
#include "native/BuildEngine.h"

#include <nlohmann/json.hpp>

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

// Exporting a project (DESIGN.md sections 7.16 and 7.17): one call that the app's Export button, "plynth export"
// and the engine links (EngineLink.h) all use. It exports the last build (build/building.blend, with any hand
// edits); it never builds. settings.profile picks the export profile (ExportJob.h): plain for Export, unreal for
// the Unreal Engine link. The plain export writes into the project's export/ folder (DESIGN.md section 5), which
// can always be deleted; a link passes its own outputFolder inside build/. The files, in that folder:
//   export/<Name>.fbx           one file per group of the project's exporter (Exporter.h) that got objects
//   export/Textures/            the images of every exported material (ExportJob.h names them)
//   export/<Stem>_Kit.fbx       the modular kit: unreal profile only, when the link's options switch it on (Kit.h)
//   export/<Stem>_Kit_layout.json  where each kit piece goes, written by core into the staging folder
//   export/<Stem>_Instances.fbx    the repeated assets once each, only when shaping.instances is on
//   export/<Stem>_instances.json   where each copy goes (ExportBudgetReport.h, schema/export-instances.schema.json)
//   export/<Stem>_materials.json   the materials and slots of the export, engine neutral (ExportMaterials.h);
//                                  written for both profiles whenever the files are written
//   export/<Stem>_assembly.json    the whole building as meshes and components with hashes (ExportAssembly.h,
//                                  schema/export-assembly.schema.json); unreal profile only, written by core after
//                                  the files are in place and listed as ExportReport::assemblyFile
//   export/IES/<name>.ies          the IES profiles the assembly's lights name (IesProfiles.h); unreal profile only
//   export/<Stem>_parts.json       with parts apart (unreal profile): the library placements and, for each distinct
//                                  Plynth-made part written once, a record with a "model" object and its placements
// The gameplay data file is written for the unreal profile only, when the link's options switch it on. The
// license report is written for both profiles when the export options switch it on.
//   export/export_report.json   the report of the last export, written for every export that got past the
//                               lock, blocked or not (schema/export-report.schema.json)
// The worker writes into export/.staging/; only when the export is not blocked does core remove the files the
// previous report lists (group files and kit files) and the old Textures/ folder, and move the new ones in. A
// blocked or failed export leaves the last good export in place. The job, result and Blender log go to
// build/export_work/.
// While it runs it holds build/build.lock, the build's lock, so a build cannot replace building.blend under it.
// Nothing in the project's plan, settings or export options is changed.

inline constexpr std::string_view kExportFolderName = "export";
inline constexpr std::string_view kExportStagingFolder = ".staging";
inline constexpr std::string_view kExportReportFileName = "export_report.json";
inline constexpr std::string_view kExportWorkFolder = "export_work"; // inside build/
inline constexpr std::string_view kExportReportFormat = "plynth-export-report";
inline constexpr int kExportReportVersion = 1;

// projectFolder / kExportFolderName.
std::filesystem::path exportFolder(const std::filesystem::path& projectFolder);

struct ExportRequest {
    std::filesystem::path projectFolder; // must exist and hold build/building.blend
    Project project;                     // the app passes what it has in memory, saved or not
    BlenderInstall blender;              // a usable install from chooseBlender
    BlenderRunOptions run{true, kBuildTimeout, {}};
    ExportSettings settings;
    // Only the kit uses it: its faces need the same slot names as the build, which makeBuildPlan works out with
    // the materials catalog, and a material gets its tile size from it only when build/materials.json has none.
    // Empty: an export with the kit switched on goes on without it (ExportKitReport).
    std::optional<LibraryPaths> library;
    // Where the files go. Empty: projectFolder/export. A link passes build/links/<id>/out; its staging folder is
    // then out/.staging and its report out/export_report.json, and export/ is never touched.
    std::filesystem::path outputFolder;
    // The kit and gameplay switches for the unreal profile, from the link's options (ExportGroups.h). Not used
    // by the plain profile.
    bool kit = false;
    bool gameplay = false;
    // Issues 281 and 295: the light rules of the link (LightBudgetPlan.h). The unreal profile always plans its lights
    // with them (unreal is then taken as true), so the job, the gameplay file and the assembly agree.
    LightRules lightRules;
    // Issue 170: an export whose job and building.blend equal the last one keeps its files. Issue 241: any other export
    // copies the files and pictures whose hash did not change (ExportReuse). False exports everything again.
    bool reuse = true;
    // Issues 183 and 184, "plynth export --format" and "--embed-textures": the plain export's file format by its
    // ExportFormat id and its textures inside the file. Empty: the project's saved plain options (ExportGroups.h).
    std::optional<std::string> format;
    std::optional<bool> embedTextures;
    // 0.5.4, "plynth export --lods": the plain export writes the simpler distance versions of the meshes that are worth
    // it into each file as an LOD group (true) or not (false). Empty: the project's saved plain options. An engine
    // link never uses it.
    std::optional<bool> lods;
    // 0.7.0: which engine exports. Native runs runNativeExport (native/NativeExport.h): it reads build/building.glb
    // instead of build/building.blend, writes GLB only and needs no Blender.
    BuildEngine engine = kDefaultBuildEngine;
};

// What happened to the modular kit in one export.
struct ExportKitReport {
    bool asked = false;      // the project's export options switch the kit on
    bool written = false;    // the kit files are now in export/
    std::string skipped;     // why it was not made, for example "No library is set, so the kit was left out."
    std::filesystem::path file;       // export/<Stem>_Kit.fbx, absolute; empty unless written
    std::filesystem::path layoutFile; // export/<Stem>_Kit_layout.json, absolute; empty unless written
    int pieces = 0;
    int placements = 0;
    long long triangles = 0;
    // The shell files no longer hold the walls the kit covers, so the assembly places the kit pieces (ExportAssembly.h).
    // False for every export until the shell is made without those walls.
    bool replacesWalls = false;
    // 0.7.0: the pieces are meshes of the link bundle, built by the plugin; the kit file named in file is not written.
    bool bundle = false;
    // The pieces whose placements are in the shell's own meshes (ExportShaping mergeParts), by id: the assembly lists
    // them but places none of them.
    std::vector<std::string> mergedPieces;
};

// The gameplay data file of an export (GameplayData.h), written by core when the export options switch it on:
// export/<Stem>_gameplay.json. An export with the switch off removes an old one; a blocked export leaves it.
inline constexpr std::string_view kGameplayFileSuffix = "_gameplay.json";

struct ExportGameplayReport {
    bool enabled = false;         // the project's export options switch it on
    std::filesystem::path file;   // absolute; empty unless written
    int rooms = 0;
    int doors = 0;
    int lights = 0;
};

// The license report of an export (LicenseReport.h), written when the export options switch it on:
// export/<Stem>_licenses.json and export/<Stem>_licenses.txt. It describes the last build, read from
// build/used-items.json and looked up in the library. Without used items it is not written and the export goes
// on. An export with the switch off removes old report files; a blocked export or a check leaves them.
inline constexpr std::string_view kLicensesJsonSuffix = "_licenses.json";
inline constexpr std::string_view kLicensesTextSuffix = "_licenses.txt";

struct ExportLicenseReport {
    bool enabled = false;            // the project's export options switch it on
    bool written = false;
    std::string reason;              // why it was not written although enabled; empty otherwise
    std::filesystem::path jsonFile;  // absolute; empty unless written
    std::filesystem::path textFile;
    int items = 0;
    int warnings = 0;
};

enum class ExportStage {
    Preparing, // "preparing": the exporter's groups, the last build's report and materials, the job
    Blender,   // "blender": the worker runs; step, index and count come from it
    Finishing, // "finishing": moving the files into export/ and writing the report
    Done,      // "done"
};

std::string_view exportStageName(ExportStage stage);

struct ExportProgress {
    ExportStage stage = ExportStage::Preparing;
    BlenderProgress blender; // filled during the Blender stage
};

// The report of one export. Also the CLI's result and export/export_report.json (exportReportToJson).
struct ExportReport {
    // Ok when the files were exported, or when settings.write was false and the checks ran. QualityFailed when a
    // check failed and the export was not forced (nothing in export/ changed, the report is written).
    // InvalidValue when the project's export mode has no exporter or the exporter refuses; BadFile when
    // export-options.json is not valid. NotFound when the project folder or build/building.blend does not exist
    // ("Build the project first."). InUse when a build or another export holds the lock. BlenderNotFound,
    // BlenderFailed (the worker's message, with the log file named), Cancelled, CannotWrite.
    Status status;
    std::string errorCode;      // the worker's error code when it gave one, for example "no_geometry"
    std::string jobId;          // "export-3f9a07c1"
    SessionTime startedAt{};
    long long elapsedMs = 0;
    std::string blenderVersion;
    std::string exporter;       // the exporter id, for example "single"
    ExportProfile profile = ExportProfile::Plain; // a report written before profiles reads as Unreal
    std::string planFingerprint;  // of the project as exported
    std::string buildFingerprint; // the plan_fingerprint of build/build.json; empty when there is none
    bool exported = false;      // the files are now in export/
    bool checkedOnly = false;   // settings.write was false
    bool forced = false;        // settings.force was true
    std::vector<std::string> overridden; // ids of the failed checks a forced export went past
    std::vector<std::filesystem::path> files; // absolute, in export/; empty unless exported
    std::vector<ExportFileOutput> fileOutputs; // group, name and counts of each entry of files, same order
    std::filesystem::path texturesFolder;     // export/Textures, absolute; empty unless exported
    int textureCount = 0;
    std::filesystem::path reportFile;         // export/export_report.json, absolute
    std::filesystem::path logFile;            // build/export_work/blender.log, once Blender ran
    long long objects = 0;
    long long triangles = 0;
    long long collisionObjects = 0;
    std::vector<QualityCheckResult> checks;   // in the order the worker ran them
    std::vector<BuildStepTime> steps;         // "prepare" from core first, then the worker's steps
    std::vector<std::string> emptyGroups;     // group ids that got no object and were not written
    std::vector<std::string> groupNotes;      // group edits that no longer apply (ExportGroupsApplied::notes)
    ExportKitReport kit;
    ExportGameplayReport gameplay;
    ExportLicenseReport licenses;
    std::vector<UsedPartSlot> partSlots;   // the part slots the export made
    long long lightmapMeshes = 0;          // meshes with a lightmap UV map for baked light
    long long lodMeshes = 0;               // meshes with simpler distance versions (unreal profile)
    long long lodFiles = 0;                // distance version files, in export/Textures/Lods
    // Plain export with LOD groups: the triangles of the meshes that have each level, level 0 (the full meshes, never
    // changed) first. Empty when no mesh got levels. Report key "lod_triangles", written only when not empty.
    std::vector<long long> lodTriangles;
    std::filesystem::path materialsFile;   // export/<Stem>_materials.json, absolute; empty unless written
    ExportBudgetReport budget;             // measureExportBudget of this export
    std::filesystem::path instancesFile;   // export/<Stem>_Instances.fbx, absolute; empty unless written
    std::filesystem::path instancesData;   // export/<Stem>_instances.json, absolute; empty unless written
    std::filesystem::path partsData;       // export/<Stem>_parts.json, absolute; empty unless written (issue 169)
    std::filesystem::path assemblyFile;    // export/<Stem>_assembly.json (ExportAssembly.h), absolute; empty unless written; "assembly_file"
    // Issue 256: export/<Stem>_Exterior.<format> and export/<Stem>_exterior.json, absolute; empty unless the export wrote
    // the outside only version ("exterior": file, data, triangles, back_planes).
    std::filesystem::path exteriorFile;
    std::filesystem::path exteriorData;
    long long exteriorTriangles = 0;
    long long exteriorBackPlanes = 0;      // openings of outside walls closed with a back plane
    // Issue 123: how the faces were told inside from outside ("interior_split"), only when the export did it.
    std::optional<ExportInteriorSplit> interiorSplit;
    long long partsPlacements = 0;         // library asset placements in partsData
    std::vector<ExportPartsAsset> partsAssets; // each asset and variant partsData places
    bool kept = false;                     // issue 170: the last export's files were kept; "kept", only when true
    // Issue 241: the files and pictures the worker copied from the last export because their hash was unchanged
    // ("reused_files", "reused_textures", only when above 0). Each file's own flag is in fileOutputs.
    int reusedFiles = 0;
    int reusedTextures = 0;
    // Issues 183 and 184: the file format by its ExportFormat id ("file_format", only when not "fbx", because
    // "format" names the report's own form), whether the
    // textures are inside the files ("embedded", only when true) and the format's reader notes ("format_notes",
    // only when not empty).
    std::string format = "fbx";
    bool embedded = false;
    std::vector<std::string> formatNotes;
    // Issue 182: what the export costs an engine, before and after the lossless cuts ("weight", only when measured).
    std::optional<ExportWeight> weight;
    // 0.7.0: the engine that wrote it ("engine", only when native) and the Plynth Link hand-off
    // (native/LinkBundle.h, "link_bundle_file", only when written).
    BuildEngine engine = BuildEngine::Blender; // report only: a report with no "engine" came from Blender
    std::filesystem::path linkBundleFile;
    // 0.7.0: a native link export of a building with library assets also writes the library manifest
    // (native/NativeLibrarySend.h). Held in memory for the send that follows; not part of the report file.
    std::filesystem::path libraryManifestFile;
    int libraryMade = 0;
    int libraryReused = 0;

    bool passed() const;     // no check failed
    int failCount() const;
    int warningCount() const;
    int errorCount() const;   // checks that broke (QualityStatus::Error); they never block
};

// Exports a project: the exporter for its export mode (findExporter(exportModeName(mode))), the project folder
// and build/building.blend, the groups of reviewExportGroups (ExportGroups.h: the plan of the last successful
// build, the saved edits for a reviewable exporter; an unreadable export-options.json is its BadFile and nothing
// runs), takes build/build.lock (as runBuild does, a stale lock is taken over), reads
// build/build.json (readBuildReport: the plan changed when its fingerprint differs from planFingerprint, or
// there is none) and build/materials.json (readBuiltMaterials; missing is an empty list), works out the part
// slots (PartSlots.h) from the built plan and that file's objects and passes them to makeExportJob, empties
// export/.staging, when the kit is switched on and a library is given modularKit of the built project with
// makeBuildPlan (that library's materials catalog, no assets), makeExportJob, runBlenderJob in
// build/export_work, readExportResult; then, when written and (passed or forced), writes the kit layout
// (kitLayoutToJson) into the staging folder when the worker wrote the kit, writes the materials file
// (exportMaterialSet with the request's library, exportMaterialsToJson) into the staging folder, moves the files
// into export/ (with the instances file and its placements file when the worker wrote one; the previous report's
// are removed with the group files),
// removes export/.staging, writes export/export_report.json and removes the lock, also after a failure. Blocks;
// the app runs it on a worker thread and passes stop for its Cancel button.
ExportReport runExport(const ExportRequest& request,
                       const std::function<void(const ExportProgress&)>& onProgress = {},
                       std::stop_token stop = {});

// The report in the form of schema/export-report.schema.json. Paths are absolute, UTF-8, forward slashes.
Json exportReportToJson(const ExportReport& report);

struct ExportReportRead {
    Status status; // NotFound when there is no export_report.json, BadFile when it is not a valid report
    ExportReport report;
};

// Reads projectFolder/export/export_report.json, for the app when it opens a project and for
// "plynth export report".
ExportReportRead readExportReport(const std::filesystem::path& projectFolder);

// Reads export_report.json in any export folder, such as a link's own output folder.
ExportReportRead readExportReportIn(const std::filesystem::path& folder);

}

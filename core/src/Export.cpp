#include "plynth/core/Export.h"

#include "BuildLockFiles.h"
#include "BuiltPlan.h"
#include "FileIo.h"

#include "plynth/core/Build.h"
#include "plynth/core/BuildJob.h"
#include "plynth/core/BuildPartial.h"
#include "plynth/core/ExportAssembly.h"
#include "plynth/core/ExportBudgetReport.h"
#include "plynth/core/ExportFormat.h"
#include "plynth/core/ExportMaterials.h"
#include "plynth/core/GameplayData.h"
#include "plynth/core/IesProfiles.h"
#include "plynth/core/JobProgress.h"
#include "plynth/core/PathLength.h"
#include "plynth/core/catalog/AssetCatalog.h"
#include "plynth/core/catalog/LicensedItems.h"
#include "plynth/core/catalog/MaterialCatalog.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/ProjectJson.h"
#include "plynth/core/QualityTargets.h"
#include "plynth/core/native/NativeExport.h"

#include <nlohmann/json.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// Gives each used part slot the label of the job's part slot with the same name, unless it already has one.
void addPartSlotLabels(std::vector<UsedPartSlot>& used, const std::vector<PartSlot>& parts)
{
    std::map<std::string, const PartSlot*> byName;
    for (const PartSlot& part : parts) byName.emplace(part.name, &part);
    for (UsedPartSlot& slot : used) {
        if (!slot.label.empty()) continue;
        if (const auto found = byName.find(slot.name); found != byName.end()) slot.label = found->second->label;
    }
}

// The shared and part slot names whose material is translucent, worked out before the worker runs from the built
// materials and the planned part slots (a part slot that names its shared slot), so the worker and the materials
// file use the same rule.
std::vector<std::string> translucentSlotNames(const std::vector<BuiltMaterial>& built, const std::vector<PartSlot>& parts,
                                              const std::optional<LibraryPaths>& library)
{
    std::vector<UsedPartSlot> used;
    for (const PartSlot& part : parts) {
        if (!part.match.slot.empty()) used.push_back({part.name, part.match.slot, part.object, {}});
    }
    const ExportMaterialSet set = exportMaterialSet(built, used, parts, {}, {}, library);
    std::set<std::string> translucentKeys;
    for (const ExportMaterial& m : set.materials) {
        if (m.blend == MaterialBlend::Translucent) translucentKeys.insert(m.key);
    }
    std::vector<std::string> names;
    for (const ExportSlot& slot : set.slotList) {
        if (translucentKeys.count(slot.material) != 0) names.push_back(slot.slot);
    }
    return names;
}

using lockfile::createExclusive;
using lockfile::epochSeconds;
using lockfile::lockIsLive;

// Holds build.lock, the build's lock, while an export runs and removes it at the end.
class ExportLock {
public:
    // Takes the lock. False when a live lock is there.
    bool take(const fs::path& file)
    {
        std::ostringstream text;
        const ProcessIdentity me = currentProcess();
        text << me.pid << " " << me.startKey << " " << epochSeconds() << "\n";
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (createExclusive(file, text.str())) {
                file_ = file;
                return true;
            }
            std::error_code ec;
            if (!fs::exists(file, ec)) continue;
            if (lockIsLive(file)) return false;
            fs::remove(file, ec);
        }
        return false;
    }

    ~ExportLock()
    {
        if (file_.empty()) return;
        std::error_code ec;
        fs::remove(file_, ec);
    }

private:
    fs::path file_;
};

// A path in the file form, or null when empty.
Json pathOrNull(const fs::path& path)
{
    return path.empty() ? Json(nullptr) : Json(pathToUtf8(path));
}

// The error code with this stable name. None when unknown.
ErrorCode errorCodeFromName(std::string_view name)
{
    for (const ErrorCode code : allErrorCodes()) {
        if (errorCodeName(code) == name) return code;
    }
    return ErrorCode::None;
}

// Milliseconds since a start.
long long since(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

// Writes export/export_report.json.
Status writeReport(const fs::path& folder, const ExportReport& report)
{
    std::error_code ec;
    fs::create_directories(folder, ec);
    const std::string text = exportReportToJson(report).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
    return fileio::writeAtomic(folder / pathFromUtf8(kExportReportFileName), text);
}

// Removes a folder and everything in it, quietly.
void removeTree(const fs::path& folder)
{
    std::error_code ec;
    fs::remove_all(folder, ec);
}

// Moves a file or folder, copying when a rename is not possible.
bool moveInto(const fs::path& from, const fs::path& to)
{
    std::error_code ec;
    fs::rename(from, to, ec);
    if (!ec) return true;
    fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    if (ec) return false;
    fs::remove_all(from, ec);
    return true;
}

// The files of the last export while a new export replaces them. take moves a file or folder aside instead of
// deleting it, place moves a new one in, and restore puts the old ones back and removes the new ones, so an export that
// fails halfway leaves the last good export as it was. discard deletes what was put aside once the new export stands.
class ReplacedFiles {
public:
    explicit ReplacedFiles(fs::path aside) : aside_(std::move(aside)) {}
    ~ReplacedFiles() { restore(); }
    ReplacedFiles(const ReplacedFiles&) = delete;
    ReplacedFiles& operator=(const ReplacedFiles&) = delete;

    // Moves a file or folder out of the way. True when it is gone from its place, or was not there.
    bool take(const fs::path& path)
    {
        std::error_code ec;
        if (!fs::exists(fs::symlink_status(path, ec))) return true;
        fs::create_directories(aside_, ec);
        const fs::path kept = aside_ / pathFromUtf8(std::to_string(taken_.size()) + "_" + pathToUtf8(path.filename()));
        fs::rename(path, kept, ec);
        if (ec) return false;
        taken_.emplace_back(path, kept);
        return true;
    }

    // Moves a new file or folder into place, after taking what is there. False when either step failed.
    bool place(const fs::path& from, const fs::path& to)
    {
        if (!take(to)) return false;
        placed_.push_back(to);
        return moveInto(from, to);
    }

    // Notes a folder or file the export made in place itself, so a restore removes it.
    void note(const fs::path& path) { placed_.push_back(path); }

    // Removes what the export placed and puts the old files back.
    void restore()
    {
        if (taken_.empty() && placed_.empty()) return;
        std::error_code ec;
        for (const fs::path& path : placed_) fs::remove_all(path, ec);
        for (auto it = taken_.rbegin(); it != taken_.rend(); ++it) {
            fs::remove_all(it->first, ec);
            fs::rename(it->second, it->first, ec);
        }
        taken_.clear();
        placed_.clear();
        fs::remove_all(aside_, ec);
    }

    // The new export stands: the old files are deleted for good.
    void discard()
    {
        std::error_code ec;
        taken_.clear();
        placed_.clear();
        fs::remove_all(aside_, ec);
    }

private:
    fs::path aside_;
    std::vector<std::pair<fs::path, fs::path>> taken_;
    std::vector<fs::path> placed_;
};

// Reads the export report in a folder.
ExportReportRead readExportReportFrom(const fs::path& folder);

// With no library, the furniture is left out and slots show the neutral look. Both are expected for a new user,
// so a check that fails only for those reasons becomes a warning. Any other finding keeps the failure.
void softenNoLibraryChecks(std::vector<QualityCheckResult>& checks)
{
    auto onlyFindings = [](const QualityCheckResult& c, std::string_view part) {
        if (c.findings.empty()) return false;
        return std::all_of(c.findings.begin(), c.findings.end(), [&](const QualityFinding& f) {
            return f.message.find(part) != std::string::npos;
        });
    };
    for (QualityCheckResult& c : checks) {
        if (c.status != QualityStatus::Fail) continue;
        const bool soft = (c.id == "build_complete" && onlyFindings(c, "No library is set, so the furniture is left out")) ||
                          (c.id == "materials" && onlyFindings(c, "so it shows the neutral"));
        if (soft) c.status = QualityStatus::Warning;
    }
}

// Says which checks failed, for the message of a blocked export.
std::string failedCheckNames(const std::vector<QualityCheckResult>& checks)
{
    std::string names;
    for (const QualityCheckResult& c : checks) {
        if (c.status != QualityStatus::Fail) continue;
        if (!names.empty()) names += ", ";
        names += c.name;
    }
    return names;
}

}

// projectFolder / "export".
fs::path exportFolder(const fs::path& projectFolder)
{
    return projectFolder / pathFromUtf8(kExportFolderName);
}

// "preparing", "blender", "finishing" or "done".
std::string_view exportStageName(ExportStage stage)
{
    switch (stage) {
    case ExportStage::Preparing: return "preparing";
    case ExportStage::Blender: return "blender";
    case ExportStage::Finishing: return "finishing";
    case ExportStage::Done: return "done";
    }
    return "preparing";
}

namespace {

// The sentence the progress file shows for a stage that has no worker step of its own.
std::string_view exportStageMessage(ExportStage stage)
{
    switch (stage) {
    case ExportStage::Preparing: return "Preparing the export";
    case ExportStage::Blender: return "Starting Blender";
    case ExportStage::Finishing: return "Writing the report";
    case ExportStage::Done: return "Done";
    }
    return "Preparing the export";
}

}

// How many checks failed.
int ExportReport::failCount() const
{
    return static_cast<int>(std::count_if(checks.begin(), checks.end(),
                                          [](const QualityCheckResult& c) { return c.status == QualityStatus::Fail; }));
}

// How many checks gave a warning.
int ExportReport::warningCount() const
{
    return static_cast<int>(std::count_if(checks.begin(), checks.end(),
                                          [](const QualityCheckResult& c) { return c.status == QualityStatus::Warning; }));
}

// How many checks broke while they ran.
int ExportReport::errorCount() const
{
    return static_cast<int>(std::count_if(checks.begin(), checks.end(),
                                          [](const QualityCheckResult& c) { return c.status == QualityStatus::Error; }));
}

// Says whether no check failed.
bool ExportReport::passed() const
{
    return failCount() == 0;
}

namespace {

// Adds up the bytes of every file an export wrote: the group files, the kit and its layout, the materials,
// placements, parts and moving piece files, the gameplay and license files and the Textures folder (issue 182).
long long exportedBytes(const ExportReport& report, const fs::path& exportDir)
{
    std::error_code ec;
    std::set<fs::path> files(report.files.begin(), report.files.end());
    for (const fs::path& file : {report.kit.file, report.kit.layoutFile, report.materialsFile, report.instancesFile,
                                 report.instancesData, report.partsData, report.assemblyFile, report.exteriorFile, report.exteriorData,
                                 report.gameplay.file, report.licenses.jsonFile, report.licenses.textFile}) {
        if (!file.empty()) files.insert(file);
    }
    std::error_code exportWalk;
    for (fs::directory_iterator it(exportDir, exportWalk), end; !exportWalk && it != end; it.increment(exportWalk)) {
        const fs::directory_entry& entry = *it;
        const std::string name = pathToUtf8(entry.path().filename());
        const auto ends = [&](std::string_view tail) {
            return name.size() > tail.size() && name.compare(name.size() - tail.size(), tail.size(), tail) == 0;
        };
        if (entry.is_regular_file(ec) && (ends(kOpeningsFileSuffix) || ends(kOpeningsDataSuffix))) files.insert(entry.path());
    }
    long long total = 0;
    for (const fs::path& file : files) {
        const auto size = fs::file_size(file, ec);
        if (!ec) total += static_cast<long long>(size);
    }
    const fs::path textures = exportDir / pathFromUtf8(kExportTexturesFolder);
    if (fs::is_directory(textures, ec)) {
        std::error_code texturesWalk;
        for (fs::recursive_directory_iterator it(textures, texturesWalk), end; !texturesWalk && it != end;
             it.increment(texturesWalk)) {
            const fs::directory_entry& entry = *it;
            if (!entry.is_regular_file(ec)) continue;
            const auto size = entry.file_size(ec);
            if (!ec) total += static_cast<long long>(size);
        }
    }
    return total;
}

}

// Exports a project.
ExportReport runExport(const ExportRequest& request, const std::function<void(const ExportProgress&)>& onProgress,
                       std::stop_token stop)
{
    if (request.engine == BuildEngine::Native) return runNativeExport(request, onProgress, stop);
    const auto started = std::chrono::steady_clock::now();
    ExportReport report;
    report.forced = request.settings.force;
    report.checkedOnly = !request.settings.write;
    report.profile = request.settings.profile;
    // The kit and the gameplay data belong to the Unreal link, so the plain profile never makes them.
    const bool unreal = request.settings.profile == ExportProfile::Unreal;
    JobProgressFile* progressFile = nullptr;
    const auto progress = [&](ExportStage stage, const BlenderProgress& blender = {}) {
        if (progressFile) progressFile->update(exportStageName(stage), blender, exportStageMessage(stage));
        if (!onProgress) return;
        ExportProgress p;
        p.stage = stage;
        p.blender = blender;
        onProgress(p);
    };
    progress(ExportStage::Preparing);

    std::error_code ec;
    if (!fs::is_directory(request.projectFolder, ec)) {
        report.status = fail(ErrorCode::NotFound, "The project folder " + pathToUtf8(request.projectFolder) + " does not exist.");
        return report;
    }
    const std::string exporterId(exportModeName(request.project.settings.exportMode));
    report.exporter = exporterId;
    const Exporter* exporter = findExporter(exporterId);
    if (!exporter) {
        const std::string mode = exporterId.empty() ? "This" : std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(exporterId[0])))) + exporterId.substr(1);
        report.status = fail(ErrorCode::InvalidValue, mode + " export is not available yet. Set the export mode of the project to single.");
        return report;
    }
    const fs::path blendFile = buildFolder(request.projectFolder) / pathFromUtf8("building.blend");
    if (!fs::is_regular_file(blendFile, ec)) {
        report.status = fail(ErrorCode::NotFound, "Build the project first.");
        return report;
    }
    if (!request.blender.usable()) {
        report.status = fail(ErrorCode::BlenderNotFound, "There is no usable Blender to export with.");
        return report;
    }
    // The groups of the built plan with the saved edits; an unreadable options file stops the export here, before
    // the lock is taken and before anything is written.
    ExportGroupReview review = reviewExportGroups(request.projectFolder, request.project);
    if (!review.status.ok()) {
        report.status = review.status;
        return report;
    }
    std::vector<ExportGroup> groups = std::move(review.groups);
    report.groupNotes = review.notes;
    // Issues 183 and 184: the plain export's file format and whether its textures go inside the files, from the
    // request or the project's saved options. An engine link always writes FBX with the textures beside it.
    std::string formatId(kFbxFormatId);
    bool embedTextures = false;
    bool lodGroups = false;
    if (!unreal) {
        formatId = request.format ? *request.format : review.options.plain.format;
        embedTextures = request.embedTextures ? *request.embedTextures : review.options.plain.embedTextures;
        lodGroups = request.lods ? *request.lods : review.options.plain.lods;
    }
    const ExportFormat* format = findExportFormat(formatId);
    if (!format) {
        std::string known;
        for (const ExportFormat* f : allExportFormats()) known += (known.empty() ? "" : ", ") + std::string(f->id());
        report.status = fail(ErrorCode::InvalidValue, "There is no export file format '" + formatId + "'. Use one of: " + known + ".");
        return report;
    }
    if (embedTextures && !format->canEmbed()) {
        report.status = fail(ErrorCode::InvalidValue, std::string(format->name()) + " files cannot hold their textures inside.");
        return report;
    }
    embedTextures = embedTextures || format->alwaysEmbeds();
    report.format = std::string(format->id());
    report.embedded = embedTextures;
    report.formatNotes = format->readerNotes(embedTextures);
    for (ExportGroup& g : groups) g.file = exportFileInFormat(g.file, *format);
    {
        std::vector<std::string> files;
        for (const ExportGroup& g : groups) files.push_back(g.file);
        const fs::path where = request.outputFolder.empty() ? exportFolder(request.projectFolder) : request.outputFolder;
        if (report.status = checkExportPaths(request.projectFolder, where, files); !report.status.ok()) return report;
    }
    report.kit.asked = unreal && request.kit;
    if (groups.empty()) {
        report.status = fail(ErrorCode::InvalidValue, "The exporter has no file to write.");
        return report;
    }

    const fs::path build = buildFolder(request.projectFolder);
    const fs::path exportDir = request.outputFolder.empty() ? exportFolder(request.projectFolder) : request.outputFolder;
    const fs::path staging = exportDir / pathFromUtf8(kExportStagingFolder);
    const fs::path work = build / pathFromUtf8(kExportWorkFolder);
    report.reportFile = exportDir / pathFromUtf8(kExportReportFileName);

    ExportLock lock;
    if (!lock.take(build / pathFromUtf8(kBuildLockFileName))) {
        report.status = fail(ErrorCode::InUse, "A build or another export of this project is running.");
        return report;
    }
    // Made only once this job holds the lock: a second attempt that is turned away never touches the cancel marker of
    // the job that runs. It ends before the lock is released, so no marker outlives the job.
    const lockfile::CancelWatch cancelWatch(build, stop);
    stop = cancelWatch.token();

    report.jobId = newJobId("export");
    report.startedAt = sessionNow();
    // Made after the lock, so the file is removed before the lock and a reader never sees it without one.
    JobProgressFile shownProgress(build, "export", report.jobId, report.startedAt);
    shownProgress.update(exportStageName(ExportStage::Preparing), {}, exportStageMessage(ExportStage::Preparing));
    progressFile = &shownProgress;
    report.planFingerprint = planFingerprint(request.project);
    report.blenderVersion = request.blender.version ? formatBlenderVersion(*request.blender.version) : std::string();

    // The last good export moves aside while the new files go in, and comes back when the export does not finish.
    ReplacedFiles replaced(exportDir / pathFromUtf8(std::string(kExportStagingFolder) + "-old"));

    // Leaves the report written and the staging folder gone, whatever went wrong.
    const auto finish = [&](bool writeIt) {
        if (report.exported) {
            replaced.discard();
        } else {
            replaced.restore();
        }
        removeTree(staging);
        report.elapsedMs = since(started);
        if (!writeIt) return;
        // Nothing was exported, so the report keeps listing the files of the last export. A later export then
        // knows which old files to remove, for example after the project was renamed.
        if (!report.exported) {
            const ExportReportRead previous = readExportReportFrom(exportDir);
            if (previous.status.ok()) {
                report.files = previous.report.files;
                report.fileOutputs = previous.report.fileOutputs;
                // The old kit files stay too, and the report keeps naming them.
                report.kit.written = previous.report.kit.written;
                report.kit.file = previous.report.kit.file;
                report.kit.layoutFile = previous.report.kit.layoutFile;
                report.kit.pieces = previous.report.kit.pieces;
                report.kit.placements = previous.report.kit.placements;
                report.kit.triangles = previous.report.kit.triangles;
                report.kit.replacesWalls = previous.report.kit.replacesWalls;
                report.kit.mergedPieces = previous.report.kit.mergedPieces;
                report.kit.bundle = previous.report.kit.bundle;
                report.partSlots = previous.report.partSlots;
                report.lightmapMeshes = previous.report.lightmapMeshes;
                report.lodMeshes = previous.report.lodMeshes;
                report.lodFiles = previous.report.lodFiles;
                report.lodTriangles = previous.report.lodTriangles;
                report.materialsFile = previous.report.materialsFile;
                report.instancesFile = previous.report.instancesFile;
                report.instancesData = previous.report.instancesData;
                report.partsData = previous.report.partsData;
                report.assemblyFile = previous.report.assemblyFile;
                report.exteriorFile = previous.report.exteriorFile;
                report.exteriorData = previous.report.exteriorData;
                report.exteriorTriangles = previous.report.exteriorTriangles;
                report.exteriorBackPlanes = previous.report.exteriorBackPlanes;
                report.interiorSplit = previous.report.interiorSplit;
                report.partsPlacements = previous.report.partsPlacements;
                report.partsAssets = previous.report.partsAssets;
            }
        }
        if (const Status written = writeReport(exportDir, report); !written.ok() && report.status.ok()) report.status = written;
    };

    const auto prepareStart = std::chrono::steady_clock::now();
    ExportBuildState buildState;
    const std::optional<BuiltPlan> builtPlan = readBuiltPlan(request.projectFolder);
    const BuildReportRead built = readBuildReport(request.projectFolder);
    if (built.status.ok()) {
        buildState.reportFound = true;
        buildState.problems = built.report.problems;
        report.buildFingerprint = built.report.planFingerprint;
        // A failed build leaves the old building.blend, so only the last successful build counts.
        if (builtPlan) report.buildFingerprint = builtPlan->fingerprint;
        else if (!built.report.status.ok()) report.buildFingerprint.clear();
        buildState.planChanged = report.buildFingerprint != report.planFingerprint;
    }
    const BuiltMaterialsRead materials = readBuiltMaterials(request.projectFolder);

    removeTree(staging);
    fs::create_directories(staging, ec);
    fs::create_directories(work, ec);
    if (ec || !fs::is_directory(staging)) {
        report.status = fail(ErrorCode::CannotWrite, "The folder " + pathToUtf8(staging) + " could not be created.");
        finish(true);
        return report;
    }
    // The scale check compares the built walls, so the expected bounds come from the plan that was built.
    Project boundsSource = request.project;
    if (builtPlan) boundsSource.plan = builtPlan->plan;
    // Every group goes to the worker with a name: the file name without its extension when it has none (the single
    // group), which is the project's file name stem.
    for (ExportGroup& g : groups) {
        if (g.name.empty()) {
            const std::string stem = pathToUtf8(pathFromUtf8(g.file).stem());
            g.name = stem.empty() ? g.id : stem;
        }
    }
    // The materials catalog of the library gives the tile size of each material (for the kit UVs) and the slot
    // names the kit needs, the same as the build made.
    std::unique_ptr<MaterialCatalog> catalog;
    if (request.library) {
        Status opened;
        catalog = MaterialCatalog::open(*request.library, opened);
    }
    std::map<std::string, TileSize> tileSizes;
    const std::vector<BuiltMaterial> builtMaterials = materials.status.ok() ? materials.materials : std::vector<BuiltMaterial>{};
    if (catalog) {
        for (const BuiltMaterial& m : builtMaterials) {
            if (m.tileSize || m.material.empty() || tileSizes.count(m.material) != 0) continue;
            if (const std::optional<MaterialRecord> record = catalog->material(m.material)) tileSizes[m.material] = record->tileSize;
        }
    }
    // The kit, when the options ask for it.
    ModularKit kit;
    bool kitInJob = false;
    if (report.kit.asked && request.settings.write) {
        if (!request.library) {
            report.kit.skipped = "No library is set, so the kit was left out.";
        } else if (!catalog) {
            report.kit.skipped = "The library materials could not be opened, so the kit was left out.";
        } else {
            const BuildPlan plan = makeBuildPlan(boundsSource, BuildAssetSource{}, buildMaterialSourceFor(*catalog));
            // An opening that cannot be built (a missing shape, one that does not fit) would leave a solid wall in
            // the kit, so the kit is left out and says why.
            const auto bad = std::find_if(plan.problems.begin(), plan.problems.end(), [](const BuildProblem& problem) {
                return problem.code == "opening_does_not_fit";
            });
            if (bad != plan.problems.end()) {
                report.kit.skipped = "The kit was left out because opening " + bad->object + " cannot be built. " + bad->message;
            } else if (std::any_of(plan.floors.begin(), plan.floors.end(), [](const FloorBuild& floor) {
                           return std::any_of(floor.openings.begin(), floor.openings.end(),
                                              [](const OpeningBuild& opening) { return opening.curve.has_value(); });
                       })) {
                // A kit piece keeps its openings flat, so a door or window in a curved wall would lose the curve.
                report.kit.skipped = "The kit was left out because a door or window stands in a curved wall, and the kit's pieces keep their openings flat.";
            } else if (boundsSource.plan.ruin) {
                // The kit's wall pieces are whole; they know nothing of the breaks and gaps a ruin cuts in the walls.
                report.kit.skipped = "The kit was left out because the plan is a ruin, and the kit's walls have no breaks.";
            } else {
                kit = modularKit(boundsSource, plan, KitKinds{true, true});
                kitInJob = !kit.pieces.empty();
                if (!kitInJob) report.kit.skipped = "The plan has no walls, so there is no kit to make.";
            }
        }
    }
    // One material slot per part, named from the plan that was built and the objects of build/materials.json.
    std::vector<PartSlot> parts;
    if (builtPlan && materials.status.ok()) parts = partSlots(builtPlan->plan, builtMaterials, materials.objects);
    // The lights of the building with the rooms that hold them: the gameplay file's data, and the light budget's plan
    // (issue 252). Worked out once, only when one of them needs it.
    std::optional<GameplayData> gameplayCache;
    const auto lightsAndRooms = [&]() -> const GameplayData& {
        if (!gameplayCache) {
            Project built = request.project;
            built.plan = review.plan;
            // The asset catalog gives the lights of lamp assets their place in the gameplay data.
            std::unique_ptr<AssetCatalog> assetCatalog;
            if (request.library) {
                Status assetsOpened;
                assetCatalog = AssetCatalog::open(*request.library, assetsOpened);
            }
            const BuildPlan geometry = makeBuildPlan(built, assetCatalog ? buildAssetSourceFor(*assetCatalog) : BuildAssetSource{});
            std::vector<GameplayLight> lights = planLights(built.plan);
            // A marker whose lamp asset carries lights is given by those spot lights in place of its own (issue 291).
            std::set<Id> lampIds;
            for (const std::vector<SpotLight>& floor : geometry.spotLights) {
                for (const SpotLight& spot : floor) lampIds.insert(spot.id);
            }
            std::erase_if(lights, [&](const GameplayLight& light) { return lampIds.count(light.id) > 0; });
            for (GameplayLight& strip : planStripLights(built.plan, geometry.stripLights)) lights.push_back(std::move(strip));
            for (GameplayLight& spot : planSpotLights(built.plan, geometry.spotLights)) lights.push_back(std::move(spot));
            gameplayCache = gameplayData(request.project.settings.name, built.plan, geometry.floors, lights);
        }
        return *gameplayCache;
    };
    ExportSettings settings = request.settings;
    settings.format = report.format;
    settings.embedTextures = embedTextures;
    settings.lodGroups = lodGroups;
    settings.budget = request.project.settings.budget;
    // Issue 241: what the last good export in this folder wrote, so the worker copies what did not change.
    if (request.reuse && request.settings.write) settings.reuse = exportReuseFrom(exportDir, request.settings.profile, report.format);
    if (unreal) {
        LightRules rules = request.lightRules;
        rules.unreal = true;
        settings.lights = planLightBudget(lightsAndRooms(), settings.budget.lightBudget, rules);
    } else if (settings.budget.lightBudget.enabled) {
        settings.lights = planLightBudget(lightsAndRooms(), settings.budget.lightBudget);
    }
    if (!unreal) applySharedExportOptions(settings.shaping, review.options.shared);
    applyProjectQualityTarget(settings.shaping, request.project.settings);
    const std::vector<std::string> translucentSlots = translucentSlotNames(builtMaterials, parts, request.library);
    Json job = makeExportJob(boundsSource, groups, builtMaterials, buildState, settings, request.projectFolder, staging,
                             report.jobId, work / pathFromUtf8(kResultFileName), kitInJob ? &kit : nullptr,
                             catalog ? &tileSizes : nullptr, &parts, &translucentSlots);
    // The worker keeps resized pictures and scene check answers here, so an export with the same inputs does not
    // make them again.
    if (request.reuse && request.settings.write) {
        job["params"]["cache"] = Json{{"folder", pathToUtf8(build / pathFromUtf8("cache"))}, {"version", 1}};
    }
    report.steps.push_back({"prepare", since(prepareStart)});

    // Issue 170: the same job, the same building.blend and the same files as the last export keep it, with no
    // Blender run. What core adds after the worker (gameplay data, licenses, the library) is part of the print.
    Json printExtra = Json::object();
    printExtra["gameplay"] = unreal && request.gameplay;
    printExtra["library"] = static_cast<bool>(request.library);
    printExtra["licenses"] = review.options.licenses.enabled;
    printExtra["force"] = request.settings.force;
    printExtra["worker_code"] = workerCodeHash(request.run.scriptsFolder.empty() ? blenderScriptsFolder() : request.run.scriptsFolder);
    printExtra["folder"] = pathToUtf8(exportDir);
    printExtra["built_plan"] = fileContentPrint(build / pathFromUtf8(kBuiltPlanFileName));
    printExtra["used_items"] = fileContentPrint(build / pathFromUtf8(kUsedItemsFileName));
    // The reuse record changes with every export, so it is not part of what the print compares.
    Json printJob = job;
    printJob["params"].erase("reuse");
    const std::string jobPrint = exportJobPrint(printJob, printExtra);
    if (request.reuse && request.settings.write) {
        const ExportReportRead last = readExportReportFrom(exportDir);
        if (last.status.ok() && last.report.status.ok() && last.report.exported && !last.report.checkedOnly &&
            last.report.forced == request.settings.force && canKeepExport(jobPrint, blendFile, readExportPrints(exportDir), exportDir)) {
            ExportReport keptReport = last.report;
            keptReport.jobId = report.jobId;
            keptReport.startedAt = report.startedAt;
            keptReport.planFingerprint = report.planFingerprint;
            keptReport.buildFingerprint = report.buildFingerprint;
            keptReport.groupNotes = report.groupNotes;
            keptReport.reportFile = report.reportFile;
            keptReport.steps = report.steps;
            keptReport.kept = true;
            keptReport.reusedFiles = 0;
            keptReport.reusedTextures = 0;
            for (ExportFileOutput& file : keptReport.fileOutputs) file.reused = false;
            for (ExportTextureOutput& texture : keptReport.budget.textures) texture.reused = false;
            report = std::move(keptReport);
            finish(true);
            if (report.status.ok()) progress(ExportStage::Done);
            return report;
        }
    }

    progress(ExportStage::Blender);
    const BlenderJobRun run = runBlenderJob(
        request.blender.executable, job, work, request.run, [&](const BlenderProgress& p) { progress(ExportStage::Blender, p); }, stop);
    report.logFile = work / pathFromUtf8(kBlenderLogFileName);

    progress(ExportStage::Finishing);
    if (!run.status.ok()) {
        report.status = run.status;
        report.errorCode = run.errorCode;
        if (run.status.code == ErrorCode::BlenderFailed) report.status.message += "\nThe log is in " + pathToUtf8(report.logFile);
        finish(!(run.status.code == ErrorCode::Cancelled && stop.stop_requested()));
        return report;
    }

    const ExportWorkerOutput out = readExportResult(run.result, report.jobId);
    if (!out.header.status.ok()) {
        report.status = fail(ErrorCode::BlenderFailed, out.header.status.message + "\nThe log is in " + pathToUtf8(report.logFile));
        report.errorCode = out.header.errorCode;
        finish(true);
        return report;
    }
    report.blenderVersion = out.header.blenderVersion;
    report.objects = out.objects;
    report.triangles = out.triangles;
    report.collisionObjects = out.collisionObjects;
    report.checks = out.checks;
    if (!request.library && request.settings.profile == ExportProfile::Unreal) softenNoLibraryChecks(report.checks);
    report.steps.insert(report.steps.end(), out.steps.begin(), out.steps.end());
    report.emptyGroups = out.emptyGroups;
    report.partSlots = out.partSlots;
    report.lightmapMeshes = out.lightmapMeshes;
    report.lodMeshes = out.lodMeshes;
    report.lodFiles = out.lodFiles;
    report.lodTriangles = out.lodTriangles;
    addPartSlotLabels(report.partSlots, parts);

    // The materials of this export, and what it holds measured against the project's budget. The budget check only
    // warns, so it never changes whether the export is blocked.
    ExportTextureFacts textureFacts;
    textureFacts.names = out.textureNames;
    textureFacts.values = out.textureValues;
    ExportMaterialSet materialSet = exportMaterialSet(builtMaterials, out.partSlots, parts, out.textures,
                                                      unreal ? std::string_view("T_") : std::string_view(), request.library,
                                                      textureFacts);
    applyLookSettings(materialSet, request.project.settings.look);
    report.budget = measureExportBudget(settings.budget, out, &materialSet);
    report.budget.target = request.project.settings.qualityTarget;
    for (const ExportFileOutput& file : out.files) report.reusedFiles += file.reused ? 1 : 0;
    for (const ExportTextureOutput& texture : out.textureFiles) report.reusedTextures += texture.reused ? 1 : 0;
    // The report speaks of the project's light budget only; the link's own rules are not a budget the user set.
    if (settings.budget.lightBudget.enabled) report.budget.lightBudget = lightBudgetOutcome(settings.lights);
    std::vector<PerformanceKitPlacement> kitPlaced;
    if (kitInJob && out.kit) {
        std::map<std::string, std::string> pieceMesh;
        for (const KitPiece& piece : kit.pieces) pieceMesh[piece.id] = piece.mesh;
        for (const KitPlacement& placement : kit.placements) {
            const auto it = pieceMesh.find(placement.piece);
            if (it != pieceMesh.end()) kitPlaced.push_back({it->second, placement.floor});
        }
    }
    report.budget.performance = measurePerformance(out, &materialSet, performanceFloorNames(builtPlan ? builtPlan->plan : request.project.plan), kitPlaced);
    report.checks.push_back(budgetCheck(report.budget, settings.shaping));

    std::vector<std::string> failed;
    for (const QualityCheckResult& c : report.checks) {
        if (c.status == QualityStatus::Fail) failed.push_back(c.id);
    }

    if (!request.settings.write) {
        finish(true);
        if (report.status.ok()) progress(ExportStage::Done);
        return report;
    }
    if (!failed.empty() && !request.settings.force) {
        report.status = fail(ErrorCode::QualityFailed, "The export was blocked because these checks failed: " + failedCheckNames(report.checks) +
                                                           ". Nothing in the export folder was changed. The findings are in the export report: run \"plynth export report\" to read them.");
        finish(true);
        return report;
    }
    // A building made only of what the kit covers has no group file left; the kit file is then the output.
    const bool kitOnly = out.files.empty() && out.kit.has_value() && kitInJob;
    if ((!out.written || out.files.empty()) && !kitOnly) {
        report.status = fail(ErrorCode::BlenderFailed, "Blender did not write the export files.\nThe log is in " + pathToUtf8(report.logFile));
        finish(true);
        return report;
    }
    for (const ExportFileOutput& file : out.files) {
        if (!fs::is_regular_file(staging / pathFromUtf8(file.file), ec)) {
            report.status = fail(ErrorCode::BlenderFailed, "Blender did not write " + file.file + ".\nThe log is in " + pathToUtf8(report.logFile));
            finish(true);
            return report;
        }
    }

    // The kit layout is written by core, next to the kit file the worker made.
    const std::string kitStem = exportFileStem(request.project.settings.name);
    const std::string layoutName = kitStem + std::string(kKitLayoutSuffix);
    const bool kitWritten = kitInJob && out.kit.has_value();
    if (kitInJob && !out.kit) report.kit.skipped = "Blender did not write the kit.";
    if (kitWritten) {
        if (!fs::is_regular_file(staging / pathFromUtf8(out.kit->file), ec)) {
            report.status = fail(ErrorCode::BlenderFailed, "Blender did not write " + out.kit->file + ".\nThe log is in " + pathToUtf8(report.logFile));
            finish(true);
            return report;
        }
        const std::string layoutText =
            kitLayoutToJson(kit, request.project.settings.name, out.kit->file).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
        if (const Status layoutWritten = fileio::writeAtomic(staging / pathFromUtf8(layoutName), layoutText); !layoutWritten.ok()) {
            report.status = layoutWritten;
            finish(true);
            return report;
        }
    }

    // The materials file is written by core from the worker's texture list and part slots, for both profiles.
    const std::string materialsName = kitStem + std::string(kExportMaterialsSuffix);
    {
        const std::string text = exportMaterialsToJson(materialSet, kitStem).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
        if (const Status materialsWritten = fileio::writeAtomic(staging / pathFromUtf8(materialsName), text); !materialsWritten.ok()) {
            report.status = materialsWritten;
            finish(true);
            return report;
        }
    }

    // The placements file is written by core, next to the instances file the worker made.
    const std::string instancesDataName = kitStem + std::string(kInstancesDataSuffix);
    const bool instancesWritten = out.instances.has_value();
    if (instancesWritten) {
        if (!fs::is_regular_file(staging / pathFromUtf8(out.instances->file), ec)) {
            report.status = fail(ErrorCode::BlenderFailed, "Blender did not write " + out.instances->file + ".\nThe log is in " + pathToUtf8(report.logFile));
            finish(true);
            return report;
        }
        const std::string text = exportInstancesToJson(*out.instances, kitStem).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
        if (const Status instancesStatus = fileio::writeAtomic(staging / pathFromUtf8(instancesDataName), text); !instancesStatus.ok()) {
            report.status = instancesStatus;
            finish(true);
            return report;
        }
    }

    // The worker writes the parts file itself, since it knows each placement's matrix.
    if (out.parts) {
        if (!fs::is_regular_file(staging / pathFromUtf8(out.parts->file), ec)) {
            report.status = fail(ErrorCode::BlenderFailed, "Blender did not write " + out.parts->file + ".\nThe log is in " + pathToUtf8(report.logFile));
            finish(true);
            return report;
        }
    }

    // The door leaves and window sashes that swing come in a file and a data file of their own.
    if (out.openings) {
        for (const std::string& name : {out.openings->file, out.openings->data}) {
            if (!fs::is_regular_file(staging / pathFromUtf8(name), ec)) {
                report.status = fail(ErrorCode::BlenderFailed, "Blender did not write " + name + ".\nThe log is in " + pathToUtf8(report.logFile));
                finish(true);
                return report;
            }
        }
    }

    // The outside only version comes in a file and a data file of its own.
    if (out.exterior) {
        for (const std::string& name : {out.exterior->file, out.exterior->data}) {
            if (!fs::is_regular_file(staging / pathFromUtf8(name), ec)) {
                report.status = fail(ErrorCode::BlenderFailed, "Blender did not write " + name + ".\nThe log is in " + pathToUtf8(report.logFile));
                finish(true);
                return report;
            }
        }
    }

    removeExportPrints(exportDir);
    // The last good export is moved aside only now, and deleted only when the new export is whole. If a file is in use
    // or a move fails, everything is put back. Only names inside the export folder are touched.
    bool moved = true;
    const ExportReportRead previous = readExportReportFrom(exportDir);
    if (previous.status.ok()) {
        for (const fs::path& old : previous.report.files) {
            if (!old.filename().empty()) moved = replaced.take(exportDir / old.filename()) && moved;
        }
        for (const fs::path& old : {previous.report.kit.file, previous.report.kit.layoutFile, previous.report.materialsFile,
                                    previous.report.instancesFile, previous.report.instancesData, previous.report.partsData,
                                    previous.report.assemblyFile, previous.report.exteriorFile, previous.report.exteriorData}) {
            if (!old.filename().empty()) moved = replaced.take(exportDir / old.filename()) && moved;
        }
        if (previous.report.budget.farOutput) moved = replaced.take(exportDir / pathFromUtf8(previous.report.budget.farOutput->file).filename()) && moved;
    }
    // The moving pieces of an earlier export go too, even when this one has none, so the engine never reads old ones.
    std::vector<fs::path> oldOpenings;
    std::error_code exportWalk;
    for (fs::directory_iterator it(exportDir, exportWalk), end; !exportWalk && it != end; it.increment(exportWalk)) {
        const fs::directory_entry& entry = *it;
        const std::string name = pathToUtf8(entry.path().filename());
        const auto ends = [&](const std::string& tail) { return name.size() > tail.size() && name.compare(name.size() - tail.size(), tail.size(), tail) == 0; };
        if (entry.is_regular_file(ec) && (ends(std::string(kOpeningsFileSuffix)) || ends(std::string(kOpeningsDataSuffix)))) oldOpenings.push_back(entry.path());
    }
    for (const fs::path& old : oldOpenings) moved = replaced.take(old) && moved;
    const fs::path textures = exportDir / pathFromUtf8(kExportTexturesFolder);
    moved = replaced.take(textures) && moved;
    // Nothing new goes in while an old file is still in the way.
    for (const ExportFileOutput& file : out.files) {
        if (!moved) break;
        const fs::path target = exportDir / pathFromUtf8(file.file);
        moved = replaced.place(staging / pathFromUtf8(file.file), target) && moved;
        report.files.push_back(target);
        report.fileOutputs.push_back(file);
        for (const ExportGroup& g : groups) {
            if (g.id == file.group) report.fileOutputs.back().name = g.name;
        }
    }
    if (kitWritten) {
        for (const std::string& name : {out.kit->file, layoutName}) {
            if (!moved) break;
            moved = replaced.place(staging / pathFromUtf8(name), exportDir / pathFromUtf8(name)) && moved;
        }
    }
    std::vector<std::string> engineFiles;
    if (instancesWritten) engineFiles.insert(engineFiles.end(), {out.instances->file, instancesDataName});
    if (out.openings) engineFiles.insert(engineFiles.end(), {out.openings->file, out.openings->data});
    if (out.exterior) engineFiles.insert(engineFiles.end(), {out.exterior->file, out.exterior->data});
    if (out.parts) engineFiles.push_back(out.parts->file);
    if (out.farOutput) engineFiles.push_back(out.farOutput->file);
    for (const std::string& name : engineFiles) {
        if (!moved) break;
        moved = replaced.place(staging / pathFromUtf8(name), exportDir / pathFromUtf8(name)) && moved;
    }
    const fs::path materialsTarget = exportDir / pathFromUtf8(materialsName);
    if (moved) moved = replaced.place(staging / pathFromUtf8(materialsName), materialsTarget);
    const fs::path stagedTextures = staging / pathFromUtf8(kExportTexturesFolder);
    if (moved && fs::is_directory(stagedTextures, ec)) {
        moved = replaced.place(stagedTextures, textures);
    } else if (moved && !report.embedded) {
        fs::create_directories(textures, ec);
        replaced.note(textures);
    }
    if (!moved) {
        replaced.restore();
        report.files.clear();
        report.fileOutputs.clear();
        report.kit.written = false;
        report.status = fail(ErrorCode::CannotWrite, "The exported files could not be moved into " + pathToUtf8(exportDir) + ". The last export is kept.");
        finish(true);
        return report;
    }
    report.materialsFile = materialsTarget;
    report.instancesFile = instancesWritten ? exportDir / pathFromUtf8(out.instances->file) : fs::path();
    report.instancesData = instancesWritten ? exportDir / pathFromUtf8(instancesDataName) : fs::path();
    report.partsData = out.parts ? exportDir / pathFromUtf8(out.parts->file) : fs::path();
    report.partsPlacements = out.parts ? out.parts->placements : 0;
    report.partsAssets = out.parts ? out.parts->assets : std::vector<ExportPartsAsset>();
    report.exteriorFile = out.exterior ? exportDir / pathFromUtf8(out.exterior->file) : fs::path();
    report.exteriorData = out.exterior ? exportDir / pathFromUtf8(out.exterior->data) : fs::path();
    report.exteriorTriangles = out.exterior ? out.exterior->triangles : 0;
    report.exteriorBackPlanes = out.exterior ? out.exterior->backPlanes : 0;
    report.interiorSplit = out.interiorSplit;
    report.kit.written = kitWritten;
    report.kit.file = kitWritten ? exportDir / pathFromUtf8(out.kit->file) : fs::path();
    report.kit.layoutFile = kitWritten ? exportDir / pathFromUtf8(layoutName) : fs::path();
    report.kit.pieces = kitWritten ? static_cast<int>(kit.pieces.size()) : 0;
    report.kit.placements = kitWritten ? static_cast<int>(kit.placements.size()) : 0;
    report.kit.triangles = kitWritten ? out.kit->triangles : 0;
    // The worker left the covered kinds out of the group files, so the assembly places the kit in their place.
    report.kit.replacesWalls = kitWritten && std::find(out.kit->covers.begin(), out.kit->covers.end(), "walls") != out.kit->covers.end();
    report.kit.mergedPieces = report.kit.replacesWalls ? out.kit->merged : std::vector<std::string>();

    // The gameplay data is written by core from the plan the build used.
    report.gameplay.enabled = unreal && request.gameplay;
    const fs::path gameplayFile = exportDir / pathFromUtf8(kitStem + std::string(kGameplayFileSuffix));
    if (report.gameplay.enabled) {
        const GameplayData& data = lightsAndRooms();
        const std::string text = gameplayToJson(data, settings.lights.enabled ? &settings.lights : nullptr).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
        if (const Status written = fileio::writeAtomic(gameplayFile, text); !written.ok()) {
            report.status = written;
            finish(true);
            return report;
        }
        report.gameplay.file = gameplayFile;
        report.gameplay.rooms = static_cast<int>(data.rooms.size());
        report.gameplay.doors = static_cast<int>(data.doors.size());
        report.gameplay.lights = static_cast<int>(data.lights.size());
    } else {
        fs::remove(gameplayFile, ec);
    }

    // The license report describes the last build and never blocks the export.
    report.licenses.enabled = review.options.licenses.enabled;
    const fs::path licensesJson = exportDir / pathFromUtf8(kitStem + std::string(kLicensesJsonSuffix));
    const fs::path licensesText = exportDir / pathFromUtf8(kitStem + std::string(kLicensesTextSuffix));
    if (report.licenses.enabled) {
        std::unique_ptr<AssetCatalog> assetCatalog;
        std::unique_ptr<MaterialCatalog> materialCatalog;
        if (request.library) {
            Status opened;
            assetCatalog = AssetCatalog::open(*request.library, opened);
            materialCatalog = MaterialCatalog::open(*request.library, opened);
        }
        const LicenseReportRead licenses = projectLicenseReport(request.projectFolder, request.project.settings.name,
                                                                assetCatalog.get(), materialCatalog.get());
        if (!licenses.status.ok()) {
            report.licenses.reason = licenses.status.message;
        } else {
            const std::string jsonText = licenseReportToJson(licenses.report).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
            const Status a = fileio::writeAtomic(licensesJson, jsonText);
            const Status b = a.ok() ? fileio::writeAtomic(licensesText, licenseReportText(licenses.report)) : a;
            if (!b.ok()) {
                report.licenses.reason = b.message;
            } else {
                report.licenses.written = true;
                report.licenses.jsonFile = licensesJson;
                report.licenses.textFile = licensesText;
                report.licenses.items = static_cast<int>(licenses.report.items.size());
                report.licenses.warnings = static_cast<int>(licenses.report.warnings.size());
            }
        }
    } else {
        fs::remove(licensesJson, ec);
        fs::remove(licensesText, ec);
    }
    // The assembly says how the building is put together from the meshes just written. The Unreal link reads it.
    const fs::path assemblyFile = exportDir / pathFromUtf8(kitStem + std::string(kExportAssemblySuffix));
    if (unreal) {
        report.texturesFolder = textures;
        Project built = request.project;
        built.plan = review.plan;
        std::unique_ptr<AssetCatalog> lampCatalog;
        if (request.library) {
            Status lampsOpened;
            lampCatalog = AssetCatalog::open(*request.library, lampsOpened);
        }
        ExportAssembly assembly = makeExportAssembly(report, kitWritten ? &kit : nullptr, built,
                                                     lampCatalog ? buildAssetSourceFor(*lampCatalog) : BuildAssetSource{},
                                                     &settings.lights);
        // The IES profiles the lights use go beside the assembly (IES/<name>.ies); a light whose profile cannot be found
        // keeps its plain beam.
        std::vector<std::string> profiles;
        for (const AssemblyComponent& c : assembly.components) {
            if (!c.ies.empty()) profiles.push_back(c.ies);
        }
        std::vector<std::string> missingProfiles;
        const Status iesWritten = writeIesFiles(request.library ? request.library->root : fs::path(), profiles,
                                                exportDir / std::string(kExportIesFolder), missingProfiles);
        if (!iesWritten.ok()) {
            report.status = iesWritten;
            finish(true);
            return report;
        }
        for (AssemblyComponent& c : assembly.components) {
            if (std::find(missingProfiles.begin(), missingProfiles.end(), c.ies) != missingProfiles.end()) {
                c.ies.clear();
                c.iesBrightness = false;
            }
        }
        if (const Status written = writeExportAssembly(assemblyFile, assembly); !written.ok()) {
            report.status = written;
            finish(true);
            return report;
        }
        report.assemblyFile = assemblyFile;
    } else {
        fs::remove(assemblyFile, ec);
    }
    report.exported = true;
    report.texturesFolder = textures;
    report.textureCount = static_cast<int>(out.textures.size());
    if (out.weight) {
        ExportWeight weight = *out.weight;
        weight.fileBytes = exportedBytes(report, exportDir);
        report.weight = weight;
    }
    if (request.settings.force) report.overridden = failed;
    // An export that cannot write them only loses the shortcut.
    writeExportPrints(exportDir, exportPrintsNow(jobPrint, blendFile, exportDir));

    finish(true);
    if (report.status.ok()) progress(ExportStage::Done);
    return report;
}

// The report in the file form.
Json exportReportToJson(const ExportReport& report)
{
    Json json = Json::object();
    json["format"] = std::string(kExportReportFormat);
    json["version"] = kExportReportVersion;
    json["ok"] = report.status.ok();
    if (report.status.ok()) {
        json["error"] = nullptr;
    } else {
        Json error = Json::object();
        error["code"] = std::string(errorCodeName(report.status.code));
        error["message"] = report.status.message;
        error["worker_code"] = report.errorCode.empty() ? Json(nullptr) : Json(report.errorCode);
        json["error"] = std::move(error);
    }
    json["exported"] = report.exported;
    json["checked_only"] = report.checkedOnly;
    json["forced"] = report.forced;
    json["overridden"] = report.overridden;
    json["job_id"] = report.jobId;
    json["started_at"] = formatSessionTime(report.startedAt);
    json["elapsed_ms"] = report.elapsedMs;
    json["blender_version"] = report.blenderVersion;
    json["exporter"] = report.exporter;
    json["profile"] = std::string(exportProfileName(report.profile));
    json["plan_fingerprint"] = report.planFingerprint;
    json["build_fingerprint"] = report.buildFingerprint.empty() ? Json(nullptr) : Json(report.buildFingerprint);

    Json outputs = Json::object();
    Json files = Json::array();
    for (const ExportFileOutput& f : report.fileOutputs) {
        Json entry = Json::object();
        entry["group"] = f.group;
        if (!f.name.empty()) entry["name"] = f.name;
        entry["file"] = f.file;
        entry["objects"] = f.objects;
        entry["triangles"] = f.triangles;
        if (f.slotCount > 0) entry["slots"] = f.slotCount;
        if (!f.role.empty()) entry["role"] = f.role;
        if (!f.hash.empty()) entry["hash"] = f.hash;
        if (f.reused) entry["reused"] = true;
        if (!f.meshes.empty()) {
            Json meshes = Json::array();
            for (const ExportMeshOutput& mesh : f.meshes) {
                Json entry = Json{{"name", mesh.name},
                                  {"slots", mesh.slotCount},
                                  {"triangles", mesh.triangles},
                                  {"translucent", mesh.translucent}};
                if (!mesh.hash.empty()) entry["hash"] = mesh.hash;
                if (!mesh.slotNames.empty()) entry["slot_names"] = mesh.slotNames;
                if (!mesh.collision.empty()) entry["collision"] = mesh.collision;
                if (!mesh.zone.empty()) entry["zone"] = mesh.zone;
                meshes.push_back(std::move(entry));
            }
            entry["meshes"] = std::move(meshes);
        }
        files.push_back(std::move(entry));
    }
    outputs["files"] = std::move(files);
    outputs["textures_folder"] = pathOrNull(report.texturesFolder);
    outputs["texture_count"] = report.textureCount;
    outputs["report_file"] = pathToUtf8(report.reportFile);
    outputs["log_file"] = pathOrNull(report.logFile);
    json["outputs"] = std::move(outputs);

    json["objects"] = report.objects;
    json["triangles"] = report.triangles;
    json["collision_objects"] = report.collisionObjects;

    Json checks = Json::array();
    for (const QualityCheckResult& c : report.checks) {
        Json findings = Json::array();
        for (const QualityFinding& f : c.findings) {
            findings.push_back(Json{{"object", f.object.empty() ? Json(nullptr) : Json(f.object)},
                                    {"plan_id", f.planId.empty() ? Json(nullptr) : Json(f.planId)},
                                    {"message", f.message}});
        }
        checks.push_back(Json{{"id", c.id},
                              {"name", c.name},
                              {"phase", std::string(qualityPhaseName(c.phase))},
                              {"status", std::string(qualityStatusName(c.status))},
                              {"message", c.message},
                              {"findings", std::move(findings)}});
    }
    json["quality"] = Json{{"passed", report.passed()},
                           {"fail_count", report.failCount()},
                           {"warning_count", report.warningCount()},
                           {"checks", std::move(checks)}};
    if (report.errorCount() > 0) json["quality"]["error_count"] = report.errorCount();

    json["groups"] = Json{{"empty", report.emptyGroups}, {"notes", report.groupNotes}};
    Json kit = Json::object();
    kit["asked"] = report.kit.asked;
    kit["written"] = report.kit.written;
    kit["skipped"] = report.kit.skipped.empty() ? Json(nullptr) : Json(report.kit.skipped);
    kit["file"] = pathOrNull(report.kit.file);
    kit["layout_file"] = pathOrNull(report.kit.layoutFile);
    kit["pieces"] = report.kit.pieces;
    kit["placements"] = report.kit.placements;
    kit["triangles"] = report.kit.triangles;
    kit["bundle"] = report.kit.bundle;
    json["kit"] = std::move(kit);
    Json gameplay = Json::object();
    gameplay["enabled"] = report.gameplay.enabled;
    gameplay["file"] = pathOrNull(report.gameplay.file);
    gameplay["rooms"] = report.gameplay.rooms;
    gameplay["doors"] = report.gameplay.doors;
    gameplay["lights"] = report.gameplay.lights;
    json["gameplay"] = std::move(gameplay);
    Json licenses = Json::object();
    licenses["enabled"] = report.licenses.enabled;
    licenses["written"] = report.licenses.written;
    licenses["reason"] = report.licenses.reason.empty() ? Json(nullptr) : Json(report.licenses.reason);
    licenses["json_file"] = pathOrNull(report.licenses.jsonFile);
    licenses["text_file"] = pathOrNull(report.licenses.textFile);
    licenses["items"] = report.licenses.items;
    licenses["warnings"] = report.licenses.warnings;
    json["licenses"] = std::move(licenses);
    Json usedSlots = Json::array();
    for (const UsedPartSlot& slot : report.partSlots) {
        Json used{{"name", slot.name}, {"base", slot.base}, {"object", slot.object}};
        if (!slot.label.empty()) used["label"] = slot.label;
        usedSlots.push_back(std::move(used));
    }
    json["part_slots"] = std::move(usedSlots);
    json["lightmap_meshes"] = report.lightmapMeshes;
    json["lod_meshes"] = report.lodMeshes;
    json["lod_files"] = report.lodFiles;
    if (!report.lodTriangles.empty()) json["lod_triangles"] = report.lodTriangles;
    json["materials_file"] = pathOrNull(report.materialsFile);
    json["budget"] = exportBudgetToJson(report.budget);
    json["instances_file"] = pathOrNull(report.instancesFile);
    json["instances_data"] = pathOrNull(report.instancesData);
    if (!report.assemblyFile.empty()) json["assembly_file"] = pathToUtf8(report.assemblyFile);
    if (!report.exteriorFile.empty()) {
        json["exterior"] = Json{{"file", pathToUtf8(report.exteriorFile)}, {"data", pathToUtf8(report.exteriorData)},
                                {"triangles", report.exteriorTriangles}, {"back_planes", report.exteriorBackPlanes}};
    }
    if (report.interiorSplit) {
        json["interior_split"] = Json{{"inside_triangles", report.interiorSplit->insideTriangles},
                                      {"outside_triangles", report.interiorSplit->outsideTriangles},
                                      {"split_objects", report.interiorSplit->splitObjects},
                                      {"inside_openings", report.interiorSplit->insideOpenings}};
    }
    if (!report.partsData.empty()) {
        Json assets = Json::array();
        for (const ExportPartsAsset& a : report.partsAssets) {
            Json materials = Json::object();
            for (const auto& [slot, id] : a.materials) materials[slot] = id;
            assets.push_back(Json{{"asset", a.asset}, {"variant", a.variant}, {"hidden_parts", a.hiddenParts}, {"materials", std::move(materials)}});
        }
        json["parts"] = Json{{"file", pathToUtf8(report.partsData)}, {"placements", report.partsPlacements}, {"assets", std::move(assets)}};
    }
    if (report.kept) json["kept"] = true;
    if (report.reusedFiles > 0) json["reused_files"] = report.reusedFiles;
    if (report.reusedTextures > 0) json["reused_textures"] = report.reusedTextures;
    if (report.format != kFbxFormatId) json["file_format"] = report.format;
    if (report.embedded) json["embedded"] = true;
    if (!report.formatNotes.empty()) json["format_notes"] = report.formatNotes;
    if (report.weight) json["weight"] = exportWeightToJson(*report.weight);
    if (report.engine == BuildEngine::Native) json["engine"] = std::string(buildEngineName(report.engine));
    if (!report.linkBundleFile.empty()) json["link_bundle_file"] = pathToUtf8(report.linkBundleFile);

    Json steps = Json::array();
    for (const BuildStepTime& s : report.steps) steps.push_back(Json{{"step", s.step}, {"ms", s.ms}});
    json["steps"] = std::move(steps);
    return json;
}

// Reads export/export_report.json.
ExportReportRead readExportReport(const fs::path& projectFolder)
{
    return readExportReportFrom(exportFolder(projectFolder));
}

ExportReportRead readExportReportIn(const fs::path& folder)
{
    return readExportReportFrom(folder);
}

namespace {

// Reads export_report.json in an export folder; the files it lists are in that folder.
ExportReportRead readExportReportFrom(const fs::path& folder)
{
    ExportReportRead result;
    const fs::path file = folder / pathFromUtf8(kExportReportFileName);
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        result.status = fail(ErrorCode::NotFound, "There is no export report in " + pathToUtf8(folder) + ".");
        return result;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        result.status = fail(ErrorCode::CannotRead, "The export report " + pathToUtf8(file) + " could not be opened.");
        return result;
    }
    const Json json = Json::parse(in, nullptr, false);
    const auto bad = [&](const std::string& why, const std::string& where) {
        result.status = fail(ErrorCode::BadFile, "The export report is not valid: " + why, where);
        result.report = {};
        return result;
    };
    if (json.is_discarded() || !json.is_object()) return bad("It is not a JSON object.", "");

    try {
        const auto member = [](const Json& object, const char* key, const std::string& where) -> const Json& {
            if (!object.is_object() || !object.contains(key)) throw std::string(where + "/" + key);
            return object[key];
        };
        const auto text = [&](const Json& object, const char* key, const std::string& where) -> std::string {
            const Json& v = member(object, key, where);
            if (!v.is_string()) throw std::string(where + "/" + key);
            return v.get<std::string>();
        };
        const auto optionalText = [&](const Json& object, const char* key, const std::string& where) -> std::string {
            const Json& v = member(object, key, where);
            if (v.is_null()) return {};
            if (!v.is_string()) throw std::string(where + "/" + key);
            return v.get<std::string>();
        };
        const auto whole = [&](const Json& object, const char* key, const std::string& where) -> long long {
            const Json& v = member(object, key, where);
            if (!v.is_number_integer() || v.get<long long>() < 0) throw std::string(where + "/" + key);
            return v.get<long long>();
        };
        const auto flag = [&](const Json& object, const char* key, const std::string& where) -> bool {
            const Json& v = member(object, key, where);
            if (!v.is_boolean()) throw std::string(where + "/" + key);
            return v.get<bool>();
        };
        const auto array = [&](const Json& object, const char* key, const std::string& where) -> const Json& {
            const Json& v = member(object, key, where);
            if (!v.is_array()) throw std::string(where + "/" + key);
            return v;
        };

        if (text(json, "format", "") != kExportReportFormat) throw std::string("/format");
        if (!json.contains("version") || json["version"] != kExportReportVersion) throw std::string("/version");
        ExportReport& report = result.report;
        if (!flag(json, "ok", "")) {
            const Json& error = member(json, "error", "");
            if (!error.is_object()) throw std::string("/error");
            report.status.code = errorCodeFromName(text(error, "code", "/error"));
            if (report.status.code == ErrorCode::None) throw std::string("/error/code");
            report.status.message = text(error, "message", "/error");
            report.errorCode = optionalText(error, "worker_code", "/error");
        }
        report.exported = flag(json, "exported", "");
        report.checkedOnly = flag(json, "checked_only", "");
        report.forced = flag(json, "forced", "");
        for (const Json& id : array(json, "overridden", "")) {
            if (!id.is_string()) throw std::string("/overridden");
            report.overridden.push_back(id.get<std::string>());
        }
        report.jobId = text(json, "job_id", "");
        const auto time = parseSessionTime(text(json, "started_at", ""));
        if (!time) throw std::string("/started_at");
        report.startedAt = *time;
        report.elapsedMs = whole(json, "elapsed_ms", "");
        report.blenderVersion = text(json, "blender_version", "");
        report.exporter = text(json, "exporter", "");
        // A report written before profiles came from the Unreal export of that time.
        report.profile = ExportProfile::Unreal;
        if (json.contains("profile")) {
            const auto profile = exportProfileFromName(text(json, "profile", ""));
            if (!profile) throw std::string("/profile");
            report.profile = *profile;
        }
        report.planFingerprint = text(json, "plan_fingerprint", "");
        report.buildFingerprint = optionalText(json, "build_fingerprint", "");

        const Json& outputs = member(json, "outputs", "");
        if (!outputs.is_object()) throw std::string("/outputs");
        const Json& files = array(outputs, "files", "/outputs");
        for (std::size_t i = 0; i < files.size(); ++i) {
            const std::string where = "/outputs/files/" + std::to_string(i);
            ExportFileOutput f;
            f.group = text(files[i], "group", where);
            f.file = text(files[i], "file", where);
            if (files[i].contains("name")) f.name = text(files[i], "name", where);
            f.objects = whole(files[i], "objects", where);
            f.triangles = whole(files[i], "triangles", where);
            if (files[i].contains("slots")) f.slotCount = static_cast<int>(whole(files[i], "slots", where));
            if (files[i].contains("role")) f.role = text(files[i], "role", where);
            if (files[i].contains("hash")) f.hash = text(files[i], "hash", where);
            if (files[i].contains("reused")) f.reused = flag(files[i], "reused", where);
            if (files[i].contains("meshes")) {
                const Json& meshes = array(files[i], "meshes", where);
                for (std::size_t k = 0; k < meshes.size(); ++k) {
                    const std::string at = where + "/meshes/" + std::to_string(k);
                    ExportMeshOutput mesh;
                    mesh.name = text(meshes[k], "name", at);
                    mesh.slotCount = static_cast<int>(whole(meshes[k], "slots", at));
                    mesh.triangles = whole(meshes[k], "triangles", at);
                    mesh.translucent = flag(meshes[k], "translucent", at);
                    if (meshes[k].contains("hash")) mesh.hash = text(meshes[k], "hash", at);
                    if (meshes[k].contains("slot_names")) {
                        const Json& names = array(meshes[k], "slot_names", at);
                        for (const Json& name : names) {
                            if (!name.is_string()) throw std::string(at + "/slot_names");
                            mesh.slotNames.push_back(name.get<std::string>());
                        }
                    }
                    if (meshes[k].contains("collision")) mesh.collision = text(meshes[k], "collision", at);
                    if (meshes[k].contains("zone")) mesh.zone = text(meshes[k], "zone", at);
                    f.meshes.push_back(std::move(mesh));
                }
            }
            report.files.push_back(folder / pathFromUtf8(f.file));
            report.fileOutputs.push_back(std::move(f));
        }
        const std::string textures = optionalText(outputs, "textures_folder", "/outputs");
        if (!textures.empty()) report.texturesFolder = pathFromUtf8(textures);
        report.textureCount = static_cast<int>(whole(outputs, "texture_count", "/outputs"));
        report.reportFile = pathFromUtf8(text(outputs, "report_file", "/outputs"));
        const std::string log = optionalText(outputs, "log_file", "/outputs");
        if (!log.empty()) report.logFile = pathFromUtf8(log);

        report.objects = whole(json, "objects", "");
        report.triangles = whole(json, "triangles", "");
        report.collisionObjects = whole(json, "collision_objects", "");

        const Json& quality = member(json, "quality", "");
        if (!quality.is_object()) throw std::string("/quality");
        const Json& checks = array(quality, "checks", "/quality");
        for (std::size_t i = 0; i < checks.size(); ++i) {
            const std::string where = "/quality/checks/" + std::to_string(i);
            QualityCheckResult c;
            c.id = text(checks[i], "id", where);
            c.name = text(checks[i], "name", where);
            const auto phase = qualityPhaseFromName(text(checks[i], "phase", where));
            if (!phase) throw std::string(where + "/phase");
            c.phase = *phase;
            const auto status = qualityStatusFromName(text(checks[i], "status", where));
            if (!status) throw std::string(where + "/status");
            c.status = *status;
            c.message = text(checks[i], "message", where);
            const Json& findings = array(checks[i], "findings", where);
            for (std::size_t k = 0; k < findings.size(); ++k) {
                const std::string at = where + "/findings/" + std::to_string(k);
                QualityFinding f;
                f.object = optionalText(findings[k], "object", at);
                f.planId = optionalText(findings[k], "plan_id", at);
                f.message = text(findings[k], "message", at);
                c.findings.push_back(std::move(f));
            }
            report.checks.push_back(std::move(c));
        }
        if (json.contains("groups")) {
            const Json& groups = json["groups"];
            if (!groups.is_object()) throw std::string("/groups");
            for (const Json& id : array(groups, "empty", "/groups")) {
                if (!id.is_string()) throw std::string("/groups/empty");
                report.emptyGroups.push_back(id.get<std::string>());
            }
            for (const Json& note : array(groups, "notes", "/groups")) {
                if (!note.is_string()) throw std::string("/groups/notes");
                report.groupNotes.push_back(note.get<std::string>());
            }
        }
        if (json.contains("kit")) {
            const Json& kit = json["kit"];
            if (!kit.is_object()) throw std::string("/kit");
            report.kit.asked = flag(kit, "asked", "/kit");
            report.kit.written = flag(kit, "written", "/kit");
            report.kit.skipped = optionalText(kit, "skipped", "/kit");
            const std::string kitFile = optionalText(kit, "file", "/kit");
            if (!kitFile.empty()) report.kit.file = pathFromUtf8(kitFile);
            const std::string layout = optionalText(kit, "layout_file", "/kit");
            if (!layout.empty()) report.kit.layoutFile = pathFromUtf8(layout);
            report.kit.pieces = static_cast<int>(whole(kit, "pieces", "/kit"));
            report.kit.placements = static_cast<int>(whole(kit, "placements", "/kit"));
            report.kit.triangles = whole(kit, "triangles", "/kit");
            // Reports before 0.7.0 have no "bundle": their kit is always a file.
            if (kit.contains("bundle")) report.kit.bundle = flag(kit, "bundle", "/kit");
        }
        if (json.contains("gameplay")) {
            const Json& gameplay = json["gameplay"];
            if (!gameplay.is_object()) throw std::string("/gameplay");
            report.gameplay.enabled = flag(gameplay, "enabled", "/gameplay");
            const std::string file = optionalText(gameplay, "file", "/gameplay");
            if (!file.empty()) report.gameplay.file = pathFromUtf8(file);
            report.gameplay.rooms = static_cast<int>(whole(gameplay, "rooms", "/gameplay"));
            report.gameplay.doors = static_cast<int>(whole(gameplay, "doors", "/gameplay"));
            report.gameplay.lights = static_cast<int>(whole(gameplay, "lights", "/gameplay"));
        }
        if (json.contains("licenses")) {
            const Json& licenses = json["licenses"];
            if (!licenses.is_object()) throw std::string("/licenses");
            report.licenses.enabled = flag(licenses, "enabled", "/licenses");
            report.licenses.written = flag(licenses, "written", "/licenses");
            report.licenses.reason = optionalText(licenses, "reason", "/licenses");
            const std::string jsonFile = optionalText(licenses, "json_file", "/licenses");
            if (!jsonFile.empty()) report.licenses.jsonFile = pathFromUtf8(jsonFile);
            const std::string textFile = optionalText(licenses, "text_file", "/licenses");
            if (!textFile.empty()) report.licenses.textFile = pathFromUtf8(textFile);
            report.licenses.items = static_cast<int>(whole(licenses, "items", "/licenses"));
            report.licenses.warnings = static_cast<int>(whole(licenses, "warnings", "/licenses"));
        }
        if (json.contains("part_slots")) {
            const Json& used = array(json, "part_slots", "");
            for (std::size_t i = 0; i < used.size(); ++i) {
                const std::string where = "/part_slots/" + std::to_string(i);
                UsedPartSlot slot;
                slot.name = text(used[i], "name", where);
                slot.base = text(used[i], "base", where);
                slot.object = text(used[i], "object", where);
                if (used[i].contains("label")) slot.label = text(used[i], "label", where);
                report.partSlots.push_back(std::move(slot));
            }
        }
        if (json.contains("lightmap_meshes")) report.lightmapMeshes = whole(json, "lightmap_meshes", "");
        if (json.contains("lod_meshes")) report.lodMeshes = whole(json, "lod_meshes", "");
        if (json.contains("lod_files")) report.lodFiles = whole(json, "lod_files", "");
        if (json.contains("lod_triangles")) {
            const Json& levels = array(json, "lod_triangles", "");
            for (std::size_t i = 0; i < levels.size(); ++i) {
                if (!levels[i].is_number_integer() || levels[i].get<long long>() < 0) {
                    throw std::string("/lod_triangles/" + std::to_string(i));
                }
                report.lodTriangles.push_back(levels[i].get<long long>());
            }
        }
        if (json.contains("materials_file")) {
            const std::string materialsFile = optionalText(json, "materials_file", "");
            if (!materialsFile.empty()) report.materialsFile = pathFromUtf8(materialsFile);
        }
        if (json.contains("budget")) {
            Status budgetStatus;
            if (const std::optional<ExportBudgetReport> budget = exportBudgetFromJson(json["budget"], budgetStatus)) report.budget = *budget;
            if (!budgetStatus.ok()) throw std::string("/budget");
        }
        if (json.contains("instances_file")) {
            const std::string path = optionalText(json, "instances_file", "");
            if (!path.empty()) report.instancesFile = pathFromUtf8(path);
        }
        if (json.contains("instances_data")) {
            const std::string path = optionalText(json, "instances_data", "");
            if (!path.empty()) report.instancesData = pathFromUtf8(path);
        }
        if (json.contains("assembly_file")) {
            const std::string path = optionalText(json, "assembly_file", "");
            if (!path.empty()) report.assemblyFile = pathFromUtf8(path);
        }
        if (json.contains("exterior") && json["exterior"].is_object()) {
            const Json& exterior = json["exterior"];
            const std::string path = text(exterior, "file", "/exterior");
            if (!path.empty()) report.exteriorFile = pathFromUtf8(path);
            const std::string data = text(exterior, "data", "/exterior");
            if (!data.empty()) report.exteriorData = pathFromUtf8(data);
            report.exteriorTriangles = whole(exterior, "triangles", "/exterior");
            report.exteriorBackPlanes = whole(exterior, "back_planes", "/exterior");
        }
        if (json.contains("interior_split") && json["interior_split"].is_object()) {
            const Json& split = json["interior_split"];
            ExportInteriorSplit found;
            found.insideTriangles = whole(split, "inside_triangles", "/interior_split");
            found.outsideTriangles = whole(split, "outside_triangles", "/interior_split");
            found.splitObjects = whole(split, "split_objects", "/interior_split");
            for (const Json& id : array(split, "inside_openings", "/interior_split")) {
                if (!id.is_string()) throw std::string("/interior_split/inside_openings");
                found.insideOpenings.push_back(id.get<std::string>());
            }
            report.interiorSplit = std::move(found);
        }
        if (json.contains("parts") && json["parts"].is_object()) {
            const Json& parts = json["parts"];
            const std::string path = text(parts, "file", "/parts");
            if (!path.empty()) report.partsData = pathFromUtf8(path);
            report.partsPlacements = whole(parts, "placements", "/parts");
            for (const Json& a : array(parts, "assets", "/parts")) {
                ExportPartsAsset asset;
                asset.asset = text(a, "asset", "/parts/assets");
                asset.variant = optionalText(a, "variant", "/parts/assets");
                for (const Json& hidden : array(a, "hidden_parts", "/parts/assets")) {
                    if (!hidden.is_string()) throw std::string("/parts/assets");
                    asset.hiddenParts.push_back(hidden.get<std::string>());
                }
                if (a.contains("materials") && a["materials"].is_object()) {
                    for (const auto& [slot, id] : a["materials"].items()) {
                        if (id.is_string()) asset.materials[slot] = id.get<std::string>();
                    }
                }
                report.partsAssets.push_back(std::move(asset));
            }
        }
        if (json.contains("kept")) report.kept = flag(json, "kept", "");
        if (json.contains("reused_files")) report.reusedFiles = static_cast<int>(whole(json, "reused_files", ""));
        if (json.contains("reused_textures")) report.reusedTextures = static_cast<int>(whole(json, "reused_textures", ""));
        if (json.contains("file_format")) report.format = text(json, "file_format", "");
        if (json.contains("embedded")) report.embedded = flag(json, "embedded", "");
        if (json.contains("engine")) {
            const std::optional<BuildEngine> engine = buildEngineFromName(text(json, "engine", ""));
            if (!engine) throw std::string("/engine");
            report.engine = *engine;
        }
        if (json.contains("link_bundle_file")) report.linkBundleFile = pathFromUtf8(text(json, "link_bundle_file", ""));
        if (json.contains("format_notes")) {
            for (const Json& note : array(json, "format_notes", "")) {
                if (!note.is_string()) throw std::string("/format_notes");
                report.formatNotes.push_back(note.get<std::string>());
            }
        }
        if (json.contains("weight")) {
            Status weightStatus;
            report.weight = exportWeightFromJson(json["weight"], weightStatus);
            if (!weightStatus.ok()) throw std::string("/weight" + weightStatus.where);
        }
        const Json& steps = array(json, "steps", "");
        for (std::size_t i = 0; i < steps.size(); ++i) {
            const std::string where = "/steps/" + std::to_string(i);
            report.steps.push_back({text(steps[i], "step", where), whole(steps[i], "ms", where)});
        }
    } catch (const std::string& where) {
        return bad("The field " + where + " is missing or has the wrong type.", where);
    }
    return result;
}

}

std::optional<ExportReuse> exportReuseFrom(const fs::path& outputFolder, ExportProfile profile, std::string_view format)
{
    const ExportReportRead last = readExportReportFrom(outputFolder);
    if (!last.status.ok() || !last.report.status.ok() || !last.report.exported || last.report.checkedOnly) return std::nullopt;
    if (last.report.profile != profile || last.report.format != format) return std::nullopt;
    const auto isHash = [](const std::string& text) {
        return text.size() == 40 && std::all_of(text.begin(), text.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
    };
    std::error_code ec;
    ExportReuse reuse;
    reuse.folder = outputFolder;
    for (const ExportFileOutput& file : last.report.fileOutputs) {
        if (!isHash(file.hash) || !fs::is_regular_file(outputFolder / pathFromUtf8(file.file), ec)) continue;
        reuse.files[file.file] = file.hash;
    }
    const fs::path textures = outputFolder / pathFromUtf8(kExportTexturesFolder);
    for (const ExportTextureOutput& texture : last.report.budget.textures) {
        if (!isHash(texture.sourceHash) || !fs::is_regular_file(textures / pathFromUtf8(texture.file), ec)) continue;
        reuse.textures[texture.file] = texture.sourceHash;
    }
    if (reuse.files.empty() && reuse.textures.empty()) return std::nullopt;
    return reuse;
}

}

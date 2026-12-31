#include "plynth/core/catalog/AssetImport.h"

#include "ImporterChoice.h"
#include "InboxMarker.h"
#include "MissingImages.h"
#include "Staging.h"
#include "../native/ConvertSupport.h"

#include "plynth/core/Process.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/catalog/AssetJobs.h"
#include "plynth/core/catalog/Integrations.h"
#include "plynth/core/catalog/StoreFetch.h"
#include "plynth/core/native/LibraryGlb.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <fstream>
#include <set>
#include <system_error>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// The write time of a file in whole seconds.
SessionTime fileTime(const fs::path& file)
{
    std::error_code ec;
    const auto time = fs::last_write_time(file, ec);
    if (ec) return {};
    const auto system = std::chrono::clock_cast<std::chrono::system_clock>(time);
    return std::chrono::time_point_cast<std::chrono::seconds>(system);
}

// Checks the asset.glb the cleanup job wrote beside asset.blend and writes asset-glb.json for it, the way the one time
// conversion does. A GLB that does not read back is removed with its textures folder so the asset converts later.
Status finishImportedGlb(const fs::path& itemFolder)
{
    std::error_code ec;
    const fs::path glb = itemFolder / pathFromUtf8(kAssetGlbFileName);
    if (!fs::is_regular_file(glb, ec)) return {};
    const auto drop = [&](Status status) {
        fs::remove(glb, ec);
        fs::remove(itemFolder / pathFromUtf8(kAssetGlbManifestName), ec);
        fs::remove_all(itemFolder / "textures", ec);
        return status;
    };
    AssetGlbManifest manifest;
    manifest.converterVersion = kAssetGlbConverterVersion;
    manifest.converter = "blend";
    manifest.sourceFile = std::string(kAssetBlendFileName);
    manifest.sourceHash = convert::fileHash16(itemFolder / pathFromUtf8(kAssetBlendFileName));
    if (manifest.sourceHash.empty()) manifest.sourceHash = std::string(16, '0');
    if (const Status described = convert::describeOutput(itemFolder, manifest); !described.ok()) return drop(described);
    manifest.key = convert::contentKey(itemFolder);
    if (const Status written = writeAssetGlbManifest(itemFolder, manifest); !written.ok()) return drop(written);
    return {};
}

// A folder that is removed when the object goes away, unless it is told to stay.
class WorkFolder {
public:
    explicit WorkFolder(fs::path path) : path_(std::move(path)) {}
    ~WorkFolder()
    {
        if (keep_) staging::unmarkLive(path_);
        else staging::removeTree(path_);
    }
    WorkFolder(const WorkFolder&) = delete;
    WorkFolder& operator=(const WorkFolder&) = delete;
    // Marks the folder as in use by this process. Call once it exists.
    void start() { staging::markLive(path_); }
    // Keeps the folder for the log, noting which source it was for.
    void keep(const std::string& source = {})
    {
        keep_ = true;
        if (!source.empty()) staging::keepSource(path_, source);
    }
    const fs::path& path() const { return path_; }

private:
    fs::path path_;
    bool keep_ = false;
};

// The part of a file or folder name that an id and a name are made from.
std::string sourceStem(const fs::path& file)
{
    fs::path p = file;
    if (!p.has_filename()) p = p.parent_path();
    std::error_code ec;
    return pathToUtf8(fs::is_directory(file, ec) ? p.filename() : p.stem());
}

// The Blender options for asset jobs: always the factory startup, so the user's add-ons cannot change results.
BlenderRunOptions assetRunOptions(const ImportContext& context)
{
    BlenderRunOptions run = context.run;
    run.factoryStartup = true;
    return run;
}

// Turns a failed Blender run into the status an import reports. The work folder is named in the message when
// it is kept.
Status blenderFailure(Status s, const fs::path& kept)
{
    if (s.code == ErrorCode::BlenderFailed && !kept.empty()) {
        s.message += "\nThe work folder was kept for the log: " + pathToUtf8(kept);
    }
    return s;
}

// Says whether a license id is one the catalog has.
bool licenseKnown(const AssetCatalog& catalog, const std::string& id)
{
    for (const LicenseEntry& l : catalog.licenses()) {
        if (l.id == id) return true;
    }
    return false;
}

// Sorted unique values.
std::vector<std::string> sortedUnique(std::vector<std::string> values)
{
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end()), values.end());
    return values;
}

// The same values without repeats, in their order.
std::vector<std::string> withoutRepeats(const std::vector<std::string>& values)
{
    std::vector<std::string> out;
    for (const std::string& v : values) {
        if (std::find(out.begin(), out.end(), v) == out.end()) out.push_back(v);
    }
    return out;
}

// Says whether a turn is 0, 90, 180 or 270 degrees.
bool quarterTurn(int degrees)
{
    return degrees == 0 || degrees == 90 || degrees == 180 || degrees == 270;
}

// Checks the parts of a request that need no catalog.
Status checkRequest(const ImportRequest& request)
{
    if (request.source.file.empty() && request.source.url.empty()) {
        return fail(ErrorCode::InvalidValue, "No file or address was given to import.");
    }
    if (!std::isfinite(request.scale) || request.scale <= 0.0) {
        return fail(ErrorCode::InvalidValue, "The scale must be a number above zero.");
    }
    if (!quarterTurn(request.rotateZ)) {
        return fail(ErrorCode::InvalidValue, "The rotation must be 0, 90, 180 or 270 degrees.");
    }
    if (!quarterTurn(request.rotateX) || !quarterTurn(request.rotateY)) {
        return fail(ErrorCode::InvalidValue, "The turns about X and Y must be 0, 90, 180 or 270 degrees.");
    }
    if (!isValidBakeSize(request.bakeSize)) {
        return fail(ErrorCode::InvalidValue, "The bake size must be 0 (match the source) or a power of two from " + std::to_string(kMinBakeSize) +
                                                 " to " + std::to_string(kMaxBakeSize) + " pixels.");
    }
    if (!request.id.empty()) {
        if (Status s = checkCatalogId(request.id); !s.ok()) return s;
    }
    if (!request.name.empty()) {
        if (Status s = checkCatalogName(request.name); !s.ok()) return s;
    }
    for (const std::string& tag : request.tags) {
        if (Status s = checkTag(tag); !s.ok()) return s;
    }
    for (const std::string& category : request.categories) {
        if (Status s = checkCatalogId(category); !s.ok()) return s;
    }
    if (!request.license.empty()) {
        if (Status s = checkCatalogId(request.license); !s.ok()) return s;
    }
    return {};
}

// Checks that the categories and license of a request are in the catalog.
Status checkAgainstCatalog(const AssetCatalog& catalog, const ImportRequest& request)
{
    if (!request.categories.empty()) {
        std::set<std::string> known;
        for (const CategoryEntry& c : catalog.categories()) known.insert(c.id);
        for (const std::string& category : request.categories) {
            if (!known.count(category)) return fail(ErrorCode::NotFound, "There is no category \"" + category + "\".");
        }
    }
    if (!request.license.empty()) {
        bool found = false;
        for (const LicenseEntry& l : catalog.licenses()) found = found || l.id == request.license;
        if (!found) return fail(ErrorCode::NotFound, "There is no license \"" + request.license + "\".");
    }
    return {};
}

// A path inside a folder for a moved entry: the same name, or the name with " (2)", " (3)" before the ending.
fs::path freeEntryName(const fs::path& folder, const fs::path& name)
{
    std::error_code ec;
    if (!fs::exists(folder / name, ec)) return folder / name;
    const std::string stem = pathToUtf8(name.stem());
    const std::string extension = pathToUtf8(name.extension());
    for (int n = 2;; ++n) {
        const fs::path candidate = folder / pathFromUtf8(stem + " (" + std::to_string(n) + ")" + extension);
        if (!fs::exists(candidate, ec)) return candidate;
    }
}

// Moves an inbox entry into done/ or failed/. The new path, or an empty path when it could not be moved.
fs::path moveEntry(const fs::path& entry, const fs::path& folder)
{
    std::error_code ec;
    fs::create_directories(folder, ec);
    const fs::path target = freeEntryName(folder, entry.filename());
    fs::rename(entry, target, ec);
    return ec ? fs::path() : target;
}

// Failures that say nothing about the entry itself: it stays in the inbox for another try.
bool leavesEntryInInbox(ErrorCode code)
{
    return code == ErrorCode::Cancelled || code == ErrorCode::BlenderNotFound || code == ErrorCode::NoLibrary ||
           code == ErrorCode::DatabaseError || code == ErrorCode::CannotWrite;
}

// Puts the files of a fresh clean in an item folder in place of the old ones. The old ones wait in oldFolder
// and are put back when a move fails.
Status swapItemFiles(const fs::path& item, const fs::path& fresh, const fs::path& oldFolder)
{
    const std::string names[] = {std::string(kAssetBlendFileName), std::string(kAssetFbxFileName),
                                 std::string(kAssetThumbFileName), std::string(kAssetTexturesFolder),
                                 std::string(kAssetGlbFileName), std::string(kAssetGlbManifestName)};
    std::error_code ec;
    fs::create_directories(oldFolder, ec);
    std::vector<std::string> parked;
    std::vector<std::string> placed;
    bool failed = static_cast<bool>(ec);
    for (const std::string& name : names) {
        if (failed) break;
        if (!fs::exists(item / pathFromUtf8(name), ec)) continue;
        fs::rename(item / pathFromUtf8(name), oldFolder / pathFromUtf8(name), ec);
        if (ec) failed = true;
        else parked.push_back(name);
    }
    for (const std::string& name : names) {
        if (failed) break;
        if (!fs::exists(fresh / pathFromUtf8(name), ec)) continue;
        fs::rename(fresh / pathFromUtf8(name), item / pathFromUtf8(name), ec);
        if (ec) failed = true;
        else placed.push_back(name);
    }
    if (!failed) return {};
    for (const std::string& name : placed) fs::rename(item / pathFromUtf8(name), fresh / pathFromUtf8(name), ec);
    for (const std::string& name : parked) fs::rename(oldFolder / pathFromUtf8(name), item / pathFromUtf8(name), ec);
    return fail(ErrorCode::CannotWrite, "The new files of the asset could not be moved into " + pathToUtf8(item) + ".");
}

// Cleans an asset that has no material maps again, from its own asset.blend, and puts the result in its folder.
// Name, categories, tags, license and source stay.
ImportOutcome recleanAsset(AssetCatalog& catalog, const ImportContext& context, AssetInfo info,
                           const std::function<void(const ImportProgress&)>& onProgress, std::stop_token stop,
                           int rotateX = 0, int rotateY = 0, int rotateZ = 0, bool allowMissingImages = false)
{
    ImportOutcome outcome;
    outcome.assetId = info.id;
    const auto report = [&](ImportStage stage, const BlenderProgress& blender = {}) {
        if (!onProgress) return;
        ImportProgress p;
        p.stage = stage;
        p.blender = blender;
        onProgress(p);
    };
    const fs::path folder = catalog.paths().assetItems / pathFromUtf8(info.id);
    const fs::path blend = folder / pathFromUtf8(kAssetBlendFileName);
    const std::string jobId = newJobId(info.id);
    WorkFolder work(catalog.paths().assetStaging / pathFromUtf8(jobId));
    const fs::path fresh = work.path() / "item";
    std::error_code ec;
    fs::create_directories(fresh, ec);
    if (ec) {
        outcome.status = fail(ErrorCode::CannotWrite, "The work folder " + pathToUtf8(work.path()) + " could not be created.");
        return outcome;
    }
    work.start();

    CleanupJob cleanup;
    cleanup.sourceFile = blend;
    cleanup.format = std::string(kFormatBlend);
    cleanup.assetId = info.id;
    cleanup.outputFolder = fresh;
    cleanup.rotateX = rotateX;
    cleanup.rotateY = rotateY;
    cleanup.rotateZ = rotateZ;
    cleanup.normal = NormalConvention::OpenGl;
    cleanup.allowMissingImages = allowMissingImages;
    cleanup.convertGlb = true;
    cleanup.triangleWarning = context.settings.triangleWarning;
    const Json job = makeCleanupJob(cleanup, jobId, work.path() / pathFromUtf8(kResultFileName));

    report(ImportStage::Blender);
    const BlenderJobRun run = runBlenderJob(
        context.blender.executable, job, work.path(), assetRunOptions(context),
        [&](const BlenderProgress& p) { report(ImportStage::Blender, p); }, stop);
    if (missingimages::stoppedForImages(run, outcome.missingImages)) {
        outcome.status = fail(ErrorCode::BlenderFailed, missingimages::stopMessage(run.status.message));
        return outcome;
    }
    if (!run.status.ok()) {
        const bool blenderProblem = run.status.code == ErrorCode::BlenderFailed;
        if (blenderProblem) {
            work.keep();
            outcome.keptWorkFolder = work.path();
        }
        outcome.status = blenderFailure(run.status, blenderProblem ? work.path() : fs::path());
        return outcome;
    }
    const AssetJobOutput out = readCleanupResult(run.result, jobId);
    if (!out.header.status.ok()) {
        work.keep();
        outcome.keptWorkFolder = work.path();
        outcome.status = fail(ErrorCode::BlenderFailed, out.header.status.message + "\nThe work folder was kept for the log: " + pathToUtf8(work.path()));
        return outcome;
    }
    if (!fs::is_regular_file(fresh / pathFromUtf8(kAssetBlendFileName), ec)) {
        work.keep();
        outcome.keptWorkFolder = work.path();
        outcome.status = fail(ErrorCode::BlenderFailed, "Blender did not save asset.blend.");
        return outcome;
    }
    if (stop.stop_requested()) {
        outcome.status = fail(ErrorCode::Cancelled, "The refresh was cancelled.");
        return outcome;
    }

    report(ImportStage::Saving);
    const bool rendered = out.thumbnailRendered && fs::is_regular_file(fresh / pathFromUtf8(kAssetThumbFileName), ec);
    if (out.fbxFile.empty()) fs::remove(fresh / pathFromUtf8(kAssetFbxFileName), ec);
    const Status glbStatus = finishImportedGlb(fresh);
    if (outcome.status = swapItemFiles(folder, fresh, work.path() / "old"); !outcome.status.ok()) return outcome;

    const QuarterTurns turns{rotateX, rotateY, rotateZ};
    if (turns != QuarterTurns{0, 0, 0}) {
        for (AssetLight& light : info.lights) light = turnedLight(light, turns, info.size.height, out.size.height);
        // Pieces measured again by this clean are already turned; older ones turn here.
        if (!out.pieces && info.pieces) {
            for (AssetMaterialPieces& material : *info.pieces) {
                for (AssetPiece& piece : material.pieces) piece = turnedPiece(piece, turns, info.size.height, out.size.height);
            }
        }
        if (info.mount) info.mount = turnedMount(*info.mount, turns);
        fs::remove(folder / pathFromUtf8(kMountPreviewName), ec);
    }
    info.size = out.size;
    info.triangles = out.triangles;
    info.objects = out.objects;
    info.materials = out.materials;
    info.textures = out.textures;
    info.materialMaps = out.materialMaps;
    info.trueGlow = true;
    info.supports = out.supports;
    if (!out.parts.empty()) info.parts = out.parts;
    if (out.pieces) info.pieces = out.pieces;
    info.collisionHulls = out.collisionHulls;
    info.blendBytes = static_cast<long long>(fs::file_size(blend, ec));
    info.blendModified = fileTime(blend);
    info.thumbnail.rendered = rendered;
    info.thumbnail.engine = rendered ? out.thumbnailEngine : "";
    info.thumbnail.renderedAt = rendered ? sessionNow() : SessionTime{};
    info.thumbnail.error = rendered ? "" : out.thumbnailError.empty() ? "The thumbnail was not rendered." : out.thumbnailError;
    info.blenderVersion = out.header.blenderVersion;
    info.warnings = out.header.warnings;
    if (!glbStatus.ok()) info.warnings.push_back({"glb_failed", "asset.glb could not be used: " + glbStatus.message});
    if (outcome.status = writeAssetInfo(folder / pathFromUtf8(kAssetInfoFileName), info); !outcome.status.ok()) return outcome;
    if (outcome.status = catalog.indexAsset(info); !outcome.status.ok()) return outcome;
    outcome.warnings = info.warnings;
    outcome.mount = info.mount;
    outcome.missingImages = missingimages::madeNeutral(info.warnings);
    if (out.look && out.look->flagged && fs::is_regular_file(folder / pathFromUtf8(kComparePictureName), ec)) {
        outcome.comparePicture = folder / pathFromUtf8(kComparePictureName);
    }
    outcome.thumbnailFailed = !rendered;
    report(ImportStage::Done);
    return outcome;
}

}

// The name used in progress lines.
std::string_view importStageName(ImportStage stage)
{
    switch (stage) {
    case ImportStage::Preparing: return "preparing";
    case ImportStage::Blender: return "blender";
    case ImportStage::Saving: return "saving";
    case ImportStage::Done: return "done";
    }
    return "preparing";
}

// Imports one file, folder or address.
ImportOutcome importAsset(AssetCatalog& catalog, const ImportContext& context, const ImportRequest& request,
                          const std::function<void(const ImportProgress&)>& onProgress, std::stop_token stop)
{
    ImportOutcome outcome;
    const auto report = [&](ImportStage stage, const BlenderProgress& blender = {}) {
        if (!onProgress) return;
        ImportProgress p;
        p.stage = stage;
        p.blender = blender;
        onProgress(p);
    };
    report(ImportStage::Preparing);

    if (outcome.status = checkRequest(request); !outcome.status.ok()) return outcome;
    const ChosenImporter<Importer> chosen = chooseAssetImporter(catalog.paths(), request);
    if (!chosen.status.ok()) {
        outcome.status = chosen.status;
        return outcome;
    }
    const Importer* importer = chosen.importer;
    if (!importer) {
        std::string suffixes;
        for (const std::string& s : importableSuffixes()) suffixes += (suffixes.empty() ? "" : ", ") + s;
        const std::string what = request.source.file.empty() ? request.source.url : pathToUtf8(request.source.file);
        std::error_code ec;
        if (!request.source.file.empty() && !fs::exists(request.source.file, ec)) {
            outcome.status = fail(ErrorCode::NotFound, "The file " + what + " was not found.");
        } else {
            outcome.status = fail(ErrorCode::InvalidValue,
                                  "Plynth cannot import " + what + ". It reads these file endings: " + suffixes +
                                      ", and folders that hold a model.");
        }
        return outcome;
    }
    outcome.importer = std::string(importer->id());
    if (outcome.status = checkAgainstCatalog(catalog, request); !outcome.status.ok()) return outcome;

    // A file gets its id now. An address without a requested id gets one after the fetch, from the name it brings.
    std::string id = request.id;
    if (!id.empty()) {
        if (catalog.idTaken(id)) {
            outcome.status = fail(ErrorCode::AlreadyExists, "The id \"" + id + "\" is already used by another asset.");
            return outcome;
        }
    } else if (!request.source.file.empty()) {
        id = uniqueCatalogId(catalogIdFromName(sourceStem(request.source.file)),
                             [&](std::string_view candidate) { return catalog.idTaken(candidate); });
    }
    if (stop.stop_requested()) {
        outcome.status = fail(ErrorCode::Cancelled, "The import was cancelled.");
        return outcome;
    }

    const LibraryPaths& library = catalog.paths();
    // The leading "_" keeps the work folder from counting as a live import of an asset with the importer's name.
    const std::string jobId = newJobId(id.empty() ? "_" + std::string(importer->id()) : id);
    WorkFolder work(library.assetStaging / pathFromUtf8(jobId));
    const fs::path itemFolder = work.path() / "item";
    std::error_code ec;
    // The folder is marked as in use before anything else is put in it, so a library init in another process
    // never sees it unmarked for longer than it takes to write the marker.
    fs::create_directories(work.path(), ec);
    if (!ec) work.start();
    if (!ec) fs::create_directories(itemFolder, ec);
    if (ec) {
        outcome.status = fail(ErrorCode::CannotWrite, "The work folder " + pathToUtf8(work.path()) + " could not be created.");
        return outcome;
    }
    const std::string sourceText = request.source.file.empty() ? request.source.url : pathToUtf8(request.source.file);

    ImportPlan plan;
    outcome.status = importer->plan(chosen.source, work.path(), plan);
    outcome.details = plan.details;
    if (!outcome.status.ok()) return outcome;

    if (plan.fetch) {
        report(ImportStage::Blender);
        const FetchRun fetched = runImportFetch(*plan.fetch, context.blender.executable, context.run, work.path(),
                                                [&](const BlenderProgress& p) { report(ImportStage::Blender, p); }, stop);
        if (!fetched.status.ok()) {
            const bool blenderProblem = fetched.status.code == ErrorCode::BlenderFailed;
            if (blenderProblem) {
                work.keep(sourceText);
                outcome.keptWorkFolder = work.path();
            }
            outcome.status = blenderFailure(fetched.status, blenderProblem ? work.path() : fs::path());
            return outcome;
        }
        if (stop.stop_requested()) {
            outcome.status = fail(ErrorCode::Cancelled, "The import was cancelled.");
            return outcome;
        }
        outcome.status = applyFetch(fetched, *plan.fetch, plan);
        outcome.details = plan.details;
        if (!outcome.status.ok()) return outcome;
    }
    if (id.empty()) {
        const std::string base = plan.defaultName.empty() ? std::string(importer->id()) : catalogIdFromName(plan.defaultName);
        id = uniqueCatalogId(base, [&](std::string_view candidate) { return catalog.idTaken(candidate); });
    }

    CleanupJob cleanup;
    cleanup.sourceFile = plan.file;
    cleanup.format = plan.format;
    cleanup.assetId = id;
    cleanup.outputFolder = itemFolder;
    cleanup.scale = request.scale;
    cleanup.rotateZ = request.rotateZ;
    cleanup.rotateX = request.rotateX;
    cleanup.rotateY = request.rotateY;
    cleanup.bakeSize = request.bakeSize;
    cleanup.surfaceBake = request.surfaceBake;
    cleanup.convertGlb = true;
    cleanup.normal = plan.fetch && request.normal == NormalConvention::Auto ? NormalConvention::OpenGl : request.normal;
    cleanup.allowMissingImages = request.allowMissingImages;
    cleanup.searchFolders = plan.searchFolders;
    if (!request.source.file.empty() && fs::is_directory(request.source.file, ec)) cleanup.sourceFolder = request.source.file;
    cleanup.triangleWarning = context.settings.triangleWarning;
    cleanup.thumbnail = ThumbnailSpec{};
    {
        const std::string wordsName = !request.name.empty() ? request.name : !plan.defaultName.empty() ? plan.defaultName : id;
        MountRequest mount;
        mount.kind = mountKindFromWords(plan.storeCategory, request.categories, request.tags, wordsName);
        mount.apply = request.autoMount && request.rotateX == 0 && request.rotateY == 0;
        mount.previewFile = itemFolder / pathFromUtf8(kMountPreviewName);
        cleanup.mount = mount;
    }
    const Json job = makeCleanupJob(cleanup, jobId, work.path() / pathFromUtf8(kResultFileName));

    report(ImportStage::Blender);
    const BlenderJobRun run = runBlenderJob(
        context.blender.executable, job, work.path(), assetRunOptions(context),
        [&](const BlenderProgress& p) { report(ImportStage::Blender, p); }, stop);
    if (missingimages::stoppedForImages(run, outcome.missingImages)) {
        outcome.status = fail(ErrorCode::BlenderFailed, missingimages::stopMessage(run.status.message));
        return outcome;
    }
    if (!run.status.ok()) {
        const bool blenderProblem = run.status.code == ErrorCode::BlenderFailed;
        if (blenderProblem) work.keep(sourceText);
        outcome.status = blenderFailure(run.status, blenderProblem ? work.path() : fs::path());
        if (blenderProblem) outcome.keptWorkFolder = work.path();
        return outcome;
    }
    const AssetJobOutput out = readCleanupResult(run.result, jobId);
    if (!out.header.status.ok()) {
        work.keep(sourceText);
        outcome.keptWorkFolder = work.path();
        outcome.status = fail(ErrorCode::BlenderFailed, out.header.status.message + "\nThe work folder was kept for the log: " + pathToUtf8(work.path()));
        return outcome;
    }
    if (stop.stop_requested()) {
        outcome.status = fail(ErrorCode::Cancelled, "The import was cancelled.");
        return outcome;
    }

    report(ImportStage::Saving);
    AssetInfo info;
    info.id = id;
    info.name = request.name;
    if (info.name.empty() && checkCatalogName(plan.defaultName).ok()) info.name = plan.defaultName;
    if (info.name.empty()) info.name = catalogNameFromStem(id);
    info.categories = withoutRepeats(request.categories);
    info.tags = sortedUnique(request.tags);
    info.license = !request.license.empty() ? request.license
                   : (!plan.license.empty() && licenseKnown(catalog, plan.license)) ? plan.license
                                                                                    : std::string(kUnknownLicenseId);
    if (checkAuthor(plan.author).ok()) info.author = plan.author;
    if (out.sourceInfo) {
        const AssetSourceNotes& said = *out.sourceInfo;
        if (info.license == kUnknownLicenseId && request.license.empty()) {
            const std::string found = licenseIdFromSource(said.licenseText, said.licenseUrl);
            if (!found.empty() && licenseKnown(catalog, found)) info.license = found;
        }
        if (info.author.empty()) info.author = authorFromSource(said.author);
        info.sourceNotes = said;
        outcome.sourceNotes = said;
    }
    info.source = {plan.sourceKind, plan.reference, sessionNow()};
    info.size = out.size;
    info.triangles = out.triangles;
    info.objects = out.objects;
    info.materials = out.materials;
    info.textures = out.textures;
    info.materialMaps = out.materialMaps;
    info.trueGlow = true;
    info.supports = out.supports;
    if (!out.parts.empty()) info.parts = out.parts;
    if (out.pieces) info.pieces = out.pieces;
    info.collisionHulls = out.collisionHulls;
    const fs::path blend = itemFolder / pathFromUtf8(kAssetBlendFileName);
    if (!fs::is_regular_file(blend, ec)) {
        outcome.status = fail(ErrorCode::BlenderFailed, "Blender did not save asset.blend.");
        work.keep(sourceText);
        outcome.keptWorkFolder = work.path();
        return outcome;
    }
    info.blendBytes = static_cast<long long>(fs::file_size(blend, ec));
    info.blendModified = fileTime(blend);
    const bool rendered = out.thumbnailRendered && fs::is_regular_file(itemFolder / pathFromUtf8(kAssetThumbFileName), ec);
    info.thumbnail.rendered = rendered;
    info.thumbnail.engine = rendered ? out.thumbnailEngine : "";
    info.thumbnail.renderedAt = rendered ? sessionNow() : SessionTime{};
    if (!rendered) {
        info.thumbnail.error = out.thumbnailError.empty() ? "The thumbnail was not rendered." : out.thumbnailError;
    }
    info.blenderVersion = out.header.blenderVersion;
    info.warnings = out.header.warnings;
    if (const Status glb = finishImportedGlb(itemFolder); !glb.ok()) {
        info.warnings.push_back({"glb_failed", "asset.glb could not be used: " + glb.message});
    }
    info.mount = out.mount;

    if (outcome.status = writeAssetInfo(itemFolder / pathFromUtf8(kAssetInfoFileName), info); !outcome.status.ok()) return outcome;
    const fs::path target = library.assetItems / pathFromUtf8(id);
    if (fs::exists(target, ec)) {
        outcome.status = fail(ErrorCode::AlreadyExists, "The id \"" + id + "\" was taken while the import ran.");
        return outcome;
    }
    fs::create_directories(library.assetItems, ec);
    fs::rename(itemFolder, target, ec);
    if (ec) {
        outcome.status = fail(ErrorCode::CannotWrite, "The asset folder could not be moved to " + pathToUtf8(target) + ".");
        return outcome;
    }
    if (outcome.status = catalog.indexAsset(info); !outcome.status.ok()) {
        fs::remove_all(target, ec);
        return outcome;
    }

    staging::removeKept(library.assetStaging, sourceText);
    outcome.assetId = id;
    outcome.warnings = info.warnings;
    outcome.missingImages = missingimages::madeNeutral(info.warnings);
    if (out.look && out.look->flagged && fs::is_regular_file(target / pathFromUtf8(kComparePictureName), ec)) {
        outcome.comparePicture = target / pathFromUtf8(kComparePictureName);
    }
    outcome.thumbnailFailed = !rendered;
    outcome.mount = info.mount;
    if (!out.mountPreviewFile.empty() && fs::is_regular_file(target / pathFromUtf8(kMountPreviewName), ec)) {
        outcome.mountPreview = target / pathFromUtf8(kMountPreviewName);
    }
    const bool keepOriginal = request.keepOriginal.value_or(context.settings.keepImportedZips);
    if (plan.originalIsZip && !keepOriginal && !request.source.file.empty()) {
        const Status removed = context.removeOriginal ? context.removeOriginal(request.source.file) : moveToRecycleBin(request.source.file);
        outcome.originalRemoved = removed.ok();
    }
    report(ImportStage::Done);
    return outcome;
}

// The inbox entries waiting for import.
std::vector<fs::path> inboxEntries(const LibraryPaths& library)
{
    std::vector<fs::path> out;
    const std::vector<std::string> suffixes = importableSuffixes();
    std::error_code ec;
    std::error_code inboxWalk;
    for (fs::directory_iterator it(library.assetInbox, inboxWalk), end; !inboxWalk && it != end;
         it.increment(inboxWalk)) {
        const fs::directory_entry& entry = *it;
        const std::string name = pathToUtf8(entry.path().filename());
        if (name.empty() || name.front() == '.' || name.front() == '~') continue;
        if (inboxmarker::alreadyImported(entry.path())) continue;
        if (entry.is_directory(ec)) {
            if (name == kLibraryInboxDoneFolder || name == kLibraryInboxFailedFolder) continue;
            out.push_back(entry.path());
        } else if (entry.is_regular_file(ec)) {
            std::string suffix = pathToUtf8(entry.path().extension());
            std::transform(suffix.begin(), suffix.end(), suffix.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (std::find(suffixes.begin(), suffixes.end(), suffix) != suffixes.end()) out.push_back(entry.path());
        }
    }
    std::sort(out.begin(), out.end(), [](const fs::path& a, const fs::path& b) {
        const std::string x = pathToUtf8(a.filename());
        const std::string y = pathToUtf8(b.filename());
        return x < y;
    });
    return out;
}

// Imports one inbox entry and moves it out of the inbox.
ImportOutcome importInboxEntry(AssetCatalog& catalog, const ImportContext& context, const fs::path& entry,
                               const std::function<void(const ImportProgress&)>& onProgress, std::stop_token stop)
{
    const LibraryPaths& library = catalog.paths();
    // A broken integrations.json says nothing about the entry, so the entry stays where it is.
    if (const IntegrationOptionsRead options = readIntegrationOptions(library); !options.status.ok()) {
        ImportOutcome refused;
        refused.status = options.status;
        return refused;
    }
    ImportRequest request;
    request.source.file = entry;
    ImportOutcome outcome = importAsset(catalog, context, request, onProgress, stop);

    std::error_code ec;
    if (outcome.status.ok()) {
        if (fs::exists(entry, ec)) {
            outcome.movedTo = moveEntry(entry, library.assetInboxDone);
            if (outcome.movedTo.empty()) {
                inboxmarker::markImported(entry, outcome.assetId);
                outcome.warnings.push_back(inboxmarker::notMovedWarning(entry, outcome.assetId));
            }
        }
        return outcome;
    }
    if (leavesEntryInInbox(outcome.status.code) || !fs::exists(entry, ec)) return outcome;
    const fs::path moved = moveEntry(entry, library.assetInboxFailed);
    outcome.movedTo = moved;
    if (!moved.empty()) {
        fs::path note = moved;
        note += ".error.txt";
        std::ofstream(note, std::ios::binary | std::ios::trunc) << outcome.status.message << "\n";
    }
    return outcome;
}

// Returns the warnings an asset keeps after its thumbnail was rendered again: what the import said about its
// materials and geometry stays, since a render cannot judge that again, and fbx_failed, the one thing a refresh
// does judge, is replaced by what the refresh said.
static std::vector<BlenderWarning> warningsAfterRefresh(const std::vector<BlenderWarning>& kept,
                                                        const std::vector<BlenderWarning>& fresh) {
    std::vector<BlenderWarning> result;
    for (const BlenderWarning& warning : kept) {
        if (warning.code != "fbx_failed") result.push_back(warning);
    }
    for (const BlenderWarning& warning : fresh) {
        if (std::find(result.begin(), result.end(), warning) == result.end()) result.push_back(warning);
    }
    return result;
}

// Measures an asset again and renders its thumbnail.
ImportOutcome refreshAsset(AssetCatalog& catalog, const ImportContext& context, std::string_view assetId,
                           const std::function<void(const ImportProgress&)>& onProgress, std::stop_token stop,
                           bool allowMissingImages)
{
    ImportOutcome outcome;
    outcome.assetId = std::string(assetId);
    const auto report = [&](ImportStage stage, const BlenderProgress& blender = {}) {
        if (!onProgress) return;
        ImportProgress p;
        p.stage = stage;
        p.blender = blender;
        onProgress(p);
    };
    report(ImportStage::Preparing);

    const auto record = catalog.asset(assetId);
    if (!record) {
        outcome.status = fail(ErrorCode::NotFound, "There is no asset \"" + std::string(assetId) + "\".");
        return outcome;
    }
    const fs::path folder = catalog.paths().assetItems / pathFromUtf8(assetId);
    const fs::path blend = folder / pathFromUtf8(kAssetBlendFileName);
    std::error_code ec;
    if (!fs::is_regular_file(blend, ec)) {
        outcome.status = fail(ErrorCode::NotFound, "The asset " + std::string(assetId) + " has no asset.blend.");
        return outcome;
    }
    AssetInfoRead read = readAssetInfo(folder / pathFromUtf8(kAssetInfoFileName), assetId);
    if (!read.status.ok()) {
        outcome.status = read.status;
        return outcome;
    }
    AssetInfo info = std::move(read.info);
    if (!hasMaterialMaps(info) || !info.parts) return recleanAsset(catalog, context, std::move(info), onProgress, stop, 0, 0, 0, allowMissingImages);

    const std::string jobId = newJobId(std::string(assetId));
    WorkFolder work(catalog.paths().assetStaging / pathFromUtf8(jobId));
    fs::create_directories(work.path(), ec);
    if (ec) {
        outcome.status = fail(ErrorCode::CannotWrite, "The work folder " + pathToUtf8(work.path()) + " could not be created.");
        return outcome;
    }
    work.start();

    ThumbnailJob thumb;
    thumb.blendFile = blend;
    thumb.outputFile = work.path() / pathFromUtf8(kAssetThumbFileName);
    thumb.measure = true;
    thumb.fbxFile = folder / pathFromUtf8(kAssetFbxFileName);
    thumb.thumbnail = ThumbnailSpec{};
    const Json job = makeThumbnailJob(thumb, jobId, work.path() / pathFromUtf8(kResultFileName));

    report(ImportStage::Blender);
    const BlenderJobRun run = runBlenderJob(
        context.blender.executable, job, work.path(), assetRunOptions(context),
        [&](const BlenderProgress& p) { report(ImportStage::Blender, p); }, stop);

    report(ImportStage::Saving);
    if (!run.status.ok()) {
        if (run.status.code == ErrorCode::BlenderFailed && run.errorCode == "render_failed") {
            info.thumbnail.rendered = false;
            info.thumbnail.error = run.status.message;
            info.thumbnail.engine.clear();
            fs::remove(folder / pathFromUtf8(kAssetThumbFileName), ec);
            if (Status s = writeAssetInfo(folder / pathFromUtf8(kAssetInfoFileName), info); s.ok()) catalog.indexAsset(info);
            outcome.thumbnailFailed = true;
            outcome.status = run.status;
            return outcome;
        }
        const bool blenderProblem = run.status.code == ErrorCode::BlenderFailed;
        if (blenderProblem) {
            work.keep();
            outcome.keptWorkFolder = work.path();
        }
        outcome.status = blenderFailure(run.status, blenderProblem ? work.path() : fs::path());
        return outcome;
    }
    const AssetJobOutput out = readThumbnailResult(run.result, jobId);
    if (!out.header.status.ok()) {
        work.keep();
        outcome.keptWorkFolder = work.path();
        outcome.status = fail(ErrorCode::BlenderFailed, out.header.status.message + "\nThe work folder was kept for the log: " + pathToUtf8(work.path()));
        return outcome;
    }

    if (out.measured) {
        info.size = out.size;
        info.triangles = out.triangles;
        info.objects = out.objects;
        info.materials = out.materials;
        info.textures = out.textures;
        if (out.pieces) info.pieces = out.pieces;
    }
    info.blendBytes = static_cast<long long>(fs::file_size(blend, ec));
    info.blendModified = fileTime(blend);
    const bool rendered = out.thumbnailRendered && fs::is_regular_file(thumb.outputFile, ec);
    if (rendered) {
        fs::copy_file(thumb.outputFile, folder / pathFromUtf8(kAssetThumbFileName), fs::copy_options::overwrite_existing, ec);
        if (ec) {
            outcome.status = fail(ErrorCode::CannotWrite, "The thumbnail could not be saved in " + pathToUtf8(folder) + ".");
            return outcome;
        }
        info.thumbnail.rendered = true;
        info.thumbnail.engine = out.thumbnailEngine;
        info.thumbnail.renderedAt = sessionNow();
        info.thumbnail.error.clear();
    } else {
        info.thumbnail.rendered = false;
        info.thumbnail.engine.clear();
        info.thumbnail.error = out.thumbnailError.empty() ? "The thumbnail was not rendered." : out.thumbnailError;
    }
    info.blenderVersion = out.header.blenderVersion;
    info.warnings = warningsAfterRefresh(info.warnings, out.header.warnings);
    if (outcome.status = writeAssetInfo(folder / pathFromUtf8(kAssetInfoFileName), info); !outcome.status.ok()) return outcome;
    if (outcome.status = catalog.indexAsset(info); !outcome.status.ok()) return outcome;
    outcome.warnings = out.header.warnings;
    outcome.thumbnailFailed = !rendered;
    report(ImportStage::Done);
    return outcome;
}

// Turns an asset upright by cleaning its own asset.blend again with the turns.
ImportOutcome reorientAsset(AssetCatalog& catalog, const ImportContext& context, std::string_view assetId,
                            int rotateX, int rotateY, int rotateZ,
                            const std::function<void(const ImportProgress&)>& onProgress, std::stop_token stop,
                            bool allowMissingImages)
{
    ImportOutcome outcome;
    outcome.assetId = std::string(assetId);
    if (!quarterTurn(rotateX) || !quarterTurn(rotateY) || !quarterTurn(rotateZ)) {
        outcome.status = fail(ErrorCode::InvalidValue, "The turns must be 0, 90, 180 or 270 degrees.");
        return outcome;
    }
    if (rotateX == 0 && rotateY == 0 && rotateZ == 0) {
        outcome.status = fail(ErrorCode::InvalidValue, "Give at least one turn that is not 0.");
        return outcome;
    }
    if (!catalog.asset(assetId)) {
        outcome.status = fail(ErrorCode::NotFound, "There is no asset \"" + std::string(assetId) + "\".");
        return outcome;
    }
    const fs::path folder = catalog.paths().assetItems / pathFromUtf8(assetId);
    std::error_code ec;
    if (!fs::is_regular_file(folder / pathFromUtf8(kAssetBlendFileName), ec)) {
        outcome.status = fail(ErrorCode::NotFound, "The asset " + std::string(assetId) + " has no asset.blend.");
        return outcome;
    }
    AssetInfoRead read = readAssetInfo(folder / pathFromUtf8(kAssetInfoFileName), assetId);
    if (!read.status.ok()) {
        outcome.status = read.status;
        return outcome;
    }
    return recleanAsset(catalog, context, std::move(read.info), onProgress, stop, rotateX, rotateY, rotateZ, allowMissingImages);
}


// Runs the mount check on an asset of the catalog and keeps what it found.
ImportOutcome checkAssetMount(AssetCatalog& catalog, const ImportContext& context, std::string_view assetId,
                              std::optional<MountKind> kind,
                              const std::function<void(const ImportProgress&)>& onProgress, std::stop_token stop)
{
    ImportOutcome outcome;
    outcome.assetId = std::string(assetId);
    const auto report = [&](ImportStage stage, const BlenderProgress& blender = {}) {
        if (!onProgress) return;
        ImportProgress p;
        p.stage = stage;
        p.blender = blender;
        onProgress(p);
    };
    report(ImportStage::Preparing);
    if (!catalog.asset(assetId)) {
        outcome.status = fail(ErrorCode::NotFound, "There is no asset \"" + std::string(assetId) + "\".");
        return outcome;
    }
    const fs::path folder = catalog.paths().assetItems / pathFromUtf8(assetId);
    std::error_code ec;
    if (!fs::is_regular_file(folder / pathFromUtf8(kAssetBlendFileName), ec)) {
        outcome.status = fail(ErrorCode::NotFound, "The asset " + std::string(assetId) + " has no asset.blend.");
        return outcome;
    }
    AssetInfoRead read = readAssetInfo(folder / pathFromUtf8(kAssetInfoFileName), assetId);
    if (!read.status.ok()) {
        outcome.status = read.status;
        return outcome;
    }
    AssetInfo info = std::move(read.info);
    MountRequest mount;
    if (kind) mount.kind = *kind;
    else if (info.mount && info.mount->kind != MountKind::Unknown) mount.kind = info.mount->kind;
    else mount.kind = mountKindFromWords({}, info.categories, info.tags, info.name);

    const std::string jobId = newJobId(std::string(assetId));
    WorkFolder work(catalog.paths().assetStaging / pathFromUtf8(jobId));
    fs::create_directories(work.path(), ec);
    if (ec) {
        outcome.status = fail(ErrorCode::CannotWrite, "The work folder " + pathToUtf8(work.path()) + " could not be created.");
        return outcome;
    }
    work.start();
    mount.previewFile = work.path() / pathFromUtf8(kMountPreviewName);

    ThumbnailJob thumb;
    thumb.blendFile = folder / pathFromUtf8(kAssetBlendFileName);
    thumb.outputFile = work.path() / pathFromUtf8(kAssetThumbFileName);
    thumb.measure = false;
    thumb.thumbnail = ThumbnailSpec{};
    thumb.thumbnail.render = false;
    thumb.mount = mount;
    const Json job = makeThumbnailJob(thumb, jobId, work.path() / pathFromUtf8(kResultFileName));

    report(ImportStage::Blender);
    const BlenderJobRun run = runBlenderJob(
        context.blender.executable, job, work.path(), assetRunOptions(context),
        [&](const BlenderProgress& p) { report(ImportStage::Blender, p); }, stop);
    report(ImportStage::Saving);
    if (!run.status.ok()) {
        const bool blenderProblem = run.status.code == ErrorCode::BlenderFailed;
        if (blenderProblem) {
            work.keep();
            outcome.keptWorkFolder = work.path();
        }
        outcome.status = blenderFailure(run.status, blenderProblem ? work.path() : fs::path());
        return outcome;
    }
    const AssetJobOutput out = readThumbnailResult(run.result, jobId);
    if (!out.header.status.ok()) {
        work.keep();
        outcome.keptWorkFolder = work.path();
        outcome.status = fail(ErrorCode::BlenderFailed, out.header.status.message + "\nThe work folder was kept for the log: " + pathToUtf8(work.path()));
        return outcome;
    }
    if (!out.mount) {
        outcome.status = fail(ErrorCode::BlenderFailed, "Blender did not report the mount of " + std::string(assetId) + ".");
        return outcome;
    }
    AssetMount found = *out.mount;
    if (info.mount) found.applied = info.mount->applied;
    info.mount = found;
    const fs::path preview = folder / pathFromUtf8(kMountPreviewName);
    fs::remove(preview, ec);
    if (!out.mountPreviewFile.empty() && fs::is_regular_file(mount.previewFile, ec)) {
        fs::copy_file(mount.previewFile, preview, fs::copy_options::overwrite_existing, ec);
        if (!ec) outcome.mountPreview = preview;
    }
    if (outcome.status = writeAssetInfo(folder / pathFromUtf8(kAssetInfoFileName), info); !outcome.status.ok()) return outcome;
    if (outcome.status = catalog.indexAsset(info); !outcome.status.ok()) return outcome;
    outcome.mount = info.mount;
    outcome.warnings = out.header.warnings;
    report(ImportStage::Done);
    return outcome;
}

}

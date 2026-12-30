#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/ProjectFiles.h>
#include <plynth/core/SetupCheck.h>
#include <plynth/core/catalog/BlenderKit.h>
#include <plynth/core/catalog/ImportPreview.h>
#include <plynth/core/catalog/Importer.h>
#include <plynth/core/catalog/Integrations.h>
#include <plynth/core/catalog/MaterialJobs.h>
#include <plynth/core/commands/ItemSizeCommands.h>

#include <memory>
#include <optional>

namespace plynth::cli {

namespace {

struct ImportOptions {
    std::string library;
    BlenderOption blender;
    std::string path;
    std::string id;
    std::string name;
    std::vector<std::string> categories;
    std::vector<std::string> tags;
    std::string license;
    double scale = 1.0;
    int rotate = 0;
    int rotateX = 0;
    int rotateY = 0;
    int bakeSize = kDefaultBakeSize;
    bool noSurfaceBake = false;
    std::string normal = "auto";
    bool allowMissingImages = false;
    bool keepOriginal = false;
    bool keepOrientation = false;
    std::string importer;
    std::vector<std::string> optionPairs;
    bool dryRun = false;
};

struct OrientOptions {
    std::string library;
    std::string project;
    BlenderOption blender;
    std::string id;
    int x = 0;
    int y = 0;
    int z = 0;
    std::string front;
    std::string top;
    bool updateItems = false;
};

struct MountOptions {
    std::string library;
    std::string project;
    BlenderOption blender;
    std::string id;
    std::string kind;
    bool apply = false;
    bool updateItems = false;
};

struct IntegrationsOptions {
    std::string library;
    BlenderOption blender;
    bool noAddons = false;
};

struct IntegrationOptions {
    std::string library;
    std::string id;
    std::vector<std::string> optionPairs;
};

struct InboxOptions {
    std::string library;
    BlenderOption blender;
};

struct RescanOptions {
    std::string library;
    BlenderOption blender;
    bool noBlender = false;
};

struct ThumbnailOptions {
    std::string library;
    BlenderOption blender;
    std::string id;
    bool allowMissingImages = false;
};

// The warnings of an import as the answer lists them.
Json warningsJson(const std::vector<BlenderWarning>& warnings) {
    Json list = Json::array();
    for (const BlenderWarning& warning : warnings) {
        Json item = Json::object();
        item["code"] = warning.code;
        item["message"] = warning.message;
        list.push_back(std::move(item));
    }
    return list;
}

// The answer form of a mount: its info.json form, whether it still needs turning, whether the proposed turn is unsure
// and the command that turns it.
Json mountAnswer(const std::string& assetId, const AssetMount& mount) {
    Json json = mountToJson(mount);
    json["needs_turn"] = mountNeedsTurn(mount);
    json["unsure"] = mountUnsure(mount);
    json["turn_command"] = mountProposesTurn(mount) ? Json("plynth assets mount " + assetId + " --apply") : Json(nullptr);
    return json;
}

// One plain sentence on a proposed mount turn.
std::string mountProposalSentence(const std::string& assetId, const AssetMount& mount) {
    const int percent = static_cast<int>(mount.confidence * 100.0 + 0.5);
    return assetId + " looks like a " + std::string(mountKindName(mount.kind)) + " item fixed by its " +
           std::string(mountFaceName(*mount.face)) + " (" + std::to_string(percent) +
           "% sure), so it was not turned. Check the picture and run plynth assets mount " + assetId + " --apply to turn it.";
}

// One plain sentence on a proposed mount turn the check is not sure of.
std::string mountUnsureSentence(const std::string& assetId, const AssetMount& mount) {
    const int percent = static_cast<int>(mount.confidence * 100.0 + 0.5);
    return assetId + " may be fixed by its " + std::string(mountFaceName(*mount.face)) + ", but the check is only " +
           std::to_string(percent) + "% sure, so it was left as it is. If the picture shows it right, run plynth assets mount " +
           assetId + " --apply.";
}

// Whether a turn is one of the four quarter turns.
bool isQuarterTurn(int degrees) {
    return degrees == 0 || degrees == 90 || degrees == 180 || degrees == 270;
}

// Imports one file, folder, zip or address, or with --dry-run shows what that would do.
Answer assetsImport(const RunContext& context, const ImportOptions& options) {
    const std::string command = "assets import";
    Answer failed;
    if (refuseEmptyBlender(command, options.blender, failed)) {
        return failed;
    }
    if (!options.id.empty()) {
        Answer badId;
        if (!checkIdArgument(command, options.id, badId)) {
            return badId;
        }
    }
    if (options.scale <= 0.0 || options.scale != options.scale) {
        return failure(command, fail(ErrorCode::InvalidValue, "The scale must be above 0."));
    }
    if (!isQuarterTurn(options.rotate)) {
        return failure(command, fail(ErrorCode::InvalidValue, "The rotation must be 0, 90, 180 or 270 degrees."));
    }
    if (!isQuarterTurn(options.rotateX) || !isQuarterTurn(options.rotateY)) {
        return failure(command,
                       fail(ErrorCode::InvalidValue, "--rotate-x and --rotate-y must be 0, 90, 180 or 270 degrees."));
    }
    if (!isValidBakeSize(options.bakeSize)) {
        return failure(command, fail(ErrorCode::InvalidValue, "--bake-size must be 0 (match the source) or a power of two from " +
                                                                  std::to_string(kMinBakeSize) + " to " +
                                                                  std::to_string(kMaxBakeSize) + "."));
    }
    const auto normal = normalConventionFromName(options.normal);
    if (!normal) {
        return failure(command, fail(ErrorCode::InvalidValue, "--normal is auto, opengl or directx."));
    }
    Json importerOptions;
    if (!parseOptionPairs(command, options.optionPairs, importerOptions, failed)) {
        return failed;
    }
    const bool address = isAddressArgument(context, options.path);
    ImportRequest request;
    if (address) {
        request.source.url = options.path;
    } else {
        request.source.file = userPath(context, options.path);
    }
    request.importer = options.importer;
    request.importerOptions = importerOptions;
    request.id = options.id;
    request.name = options.name;
    request.categories = options.categories;
    request.tags = options.tags;
    request.license = options.license;
    request.scale = options.scale;
    request.rotateZ = options.rotate;
    request.rotateX = options.rotateX;
    request.rotateY = options.rotateY;
    request.bakeSize = options.bakeSize;
    request.surfaceBake = !options.noSurfaceBake;
    request.normal = *normal;
    request.allowMissingImages = options.allowMissingImages;
    request.autoMount = !options.keepOrientation;
    if (options.keepOriginal) {
        request.keepOriginal = true;
    }
    if (!options.importer.empty() && findImporter(options.importer) == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no importer called " + options.importer + "."));
    }
    if (options.dryRun) {
        MachineSettings settings;
        LibraryPaths paths;
        if (!chooseLibraryFolder(command, context, options.library, settings, paths, failed)) {
            return failed;
        }
        const ImportPreview preview = previewAssetImport(paths, request);
        if (!preview.status.ok()) {
            return failure(command, preview.status);
        }
        return success(command, importPreviewToJson(preview));
    }
    OpenedCatalog opened;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    if (options.importer.empty() && !pickImporter(request.source)) {
        if (address) {
            return failure(command, parseBlenderKitAddress(options.path).status);
        }
        std::string endings;
        for (const std::string& suffix : importableSuffixes()) {
            endings += (endings.empty() ? "" : ", ") + suffix;
        }
        return failure(command, fail(ErrorCode::InvalidValue, "Plynth cannot import " + options.path +
                                                                  ". It reads " + endings + " files and folders "
                                                                  "that hold one."));
    }
    ImportContext importContext;
    if (!makeImportContext(command, context, opened, options.blender, importContext, failed)) {
        return failed;
    }
    const ImportOutcome outcome = importAsset(*opened.catalog, importContext, request, {}, stopToken(context));
    if (!outcome.status.ok()) {
        return failure(command, outcome.status);
    }
    Json result = Json::object();
    const auto record = opened.catalog->asset(outcome.assetId);
    result["asset"] = record ? assetEntry(*record) : Json(nullptr);
    result["importer"] = outcome.importer;
    result["thumbnail_failed"] = outcome.thumbnailFailed;
    result["original_removed"] = outcome.originalRemoved;
    if (!outcome.missingImages.empty()) result["missing_images"] = outcome.missingImages;
    if (!outcome.comparePicture.empty()) result["compare_picture"] = pathToUtf8(outcome.comparePicture);
    if (outcome.sourceNotes) result["source_notes"] = sourceNotesToJson(*outcome.sourceNotes);
    if (outcome.mount) result["mount"] = mountAnswer(outcome.assetId, *outcome.mount);
    if (!outcome.mountPreview.empty()) result["mount_preview"] = pathToUtf8(outcome.mountPreview);
    for (const BlenderWarning& warning : outcome.warnings) {
        if (warning.code == "maybe_lying") {
            result["orient_command"] = "plynth assets orient " + outcome.assetId + " --x 90";
        }
    }
    Answer answer = success(command, std::move(result));
    for (const BlenderWarning& warning : outcome.warnings) {
        answer.warnings.push_back({warning.code, warning.message});
    }
    if (outcome.mount && mountNeedsTurn(*outcome.mount)) {
        answer.warnings.push_back({"mount_not_turned", mountProposalSentence(outcome.assetId, *outcome.mount)});
    } else if (outcome.mount && mountUnsure(*outcome.mount)) {
        answer.warnings.push_back({"mount_unsure", mountUnsureSentence(outcome.assetId, *outcome.mount)});
    }
    return answer;
}

// Imports everything waiting in the library's inbox. Failures are listed, not refused.
Answer assetsInbox(const RunContext& context, const InboxOptions& options) {
    const std::string command = "assets inbox";
    OpenedCatalog opened;
    Answer failed;
    if (refuseEmptyBlender(command, options.blender, failed)) {
        return failed;
    }
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    const std::vector<std::filesystem::path> entries = inboxEntries(opened.paths);
    Json imported = Json::array();
    Json details = Json::array();
    Json problems = Json::array();
    std::vector<AnswerWarning> warnings;
    if (!entries.empty()) {
        ImportContext importContext;
        if (!makeImportContext(command, context, opened, options.blender, importContext, failed)) {
            return failed;
        }
        for (const std::filesystem::path& entry : entries) {
            const ImportOutcome outcome = importInboxEntry(*opened.catalog, importContext, entry, {}, stopToken(context));
            // Ctrl+C ends the whole run, not only this entry.
            if (outcome.status.code == ErrorCode::Cancelled) {
                return failure(command, outcome.status);
            }
            if (outcome.status.ok()) {
                imported.push_back(outcome.assetId);
                Json detail = Json::object();
                detail["id"] = outcome.assetId;
                detail["entry"] = pathToUtf8(entry.filename());
                detail["thumbnail_failed"] = outcome.thumbnailFailed;
                Json list = Json::array();
                for (const BlenderWarning& warning : outcome.warnings) {
                    list.push_back(Json{{"code", warning.code}, {"message", warning.message}});
                    warnings.push_back({warning.code, outcome.assetId + ": " + warning.message});
                }
                detail["warnings"] = std::move(list);
                details.push_back(std::move(detail));
            } else {
                Json item = Json::object();
                item["entry"] = pathToUtf8(entry.filename());
                item["code"] = std::string(errorCodeName(outcome.status.code));
                item["message"] = outcome.status.message;
                problems.push_back(std::move(item));
            }
        }
    }
    Json result = Json::object();
    result["imported"] = std::move(imported);
    result["imported_details"] = std::move(details);
    result["failed"] = std::move(problems);
    result["remaining"] = inboxEntries(opened.paths).size();
    Answer answer = success(command, std::move(result));
    answer.warnings = std::move(warnings);
    return answer;
}

// Rebuilds the index from disk and measures the assets that changed.
Answer assetsRescan(const RunContext& context, const RescanOptions& options) {
    const std::string command = "assets rescan";
    OpenedCatalog opened;
    Answer failed;
    if (refuseEmptyBlender(command, options.blender, failed)) {
        return failed;
    }
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    return success(command, rescanAndRefresh(command, context, opened, options.blender, options.noBlender));
}

// Measures an asset again and renders a new thumbnail.
Answer assetsThumbnail(const RunContext& context, const ThumbnailOptions& options) {
    const std::string command = "assets thumbnail";
    Answer badId;
    if (!checkIdArgument(command, options.id, badId)) {
        return badId;
    }
    OpenedCatalog opened;
    Answer failed;
    if (refuseEmptyBlender(command, options.blender, failed)) {
        return failed;
    }
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    if (!opened.catalog->asset(options.id)) {
        return failure(command, fail(ErrorCode::NotFound, "There is no asset " + options.id + "."));
    }
    ImportContext importContext;
    if (!makeImportContext(command, context, opened, options.blender, importContext, failed)) {
        return failed;
    }
    const ImportOutcome outcome = refreshAsset(*opened.catalog, importContext, options.id, {}, stopToken(context),
                                            options.allowMissingImages);
    if (!outcome.status.ok()) {
        return failure(command, outcome.status);
    }
    return success(command, assetEntry(*opened.catalog->asset(options.id)));
}

// Gives the items of an asset in the project the asset's size, as one undo step, and counts those that changed.
Answer updatePlacedSizes(const std::string& command, const RunContext& context, const std::string& project,
                         const AssetRecord& record, std::size_t& updated) {
    const ItemSize size{record.size.width, record.size.depth, record.size.height};
    return editProject(command, context, project, [&](Document& document) {
        for (const Floor& floor : document.plan().floors) {
            for (const Item& item : floor.items) {
                if (item.asset == record.id && !(item.size == size)) {
                    ++updated;
                }
            }
        }
        if (auto update = updateItemSizesCommand(document.project(), record.id, size)) {
            Answer refused;
            if (!runCommand(command, document, std::move(update), refused)) {
                return refused;
            }
        }
        return success(command, Json::object());
    });
}

// Finds the face an asset is fixed by and shows it; with --apply turns the asset so that face is in place, and with
// --update-items gives its placed items the new size.
Answer assetsMount(const RunContext& context, const MountOptions& options) {
    const std::string command = "assets mount";
    Answer failed;
    if (!checkIdArgument(command, options.id, failed)) {
        return failed;
    }
    if (refuseEmptyBlender(command, options.blender, failed)) {
        return failed;
    }
    std::optional<MountKind> kind;
    if (!options.kind.empty()) {
        kind = mountKindFromName(options.kind);
        if (!kind || *kind == MountKind::Unknown) {
            return failure(command, fail(ErrorCode::InvalidValue, "--kind is ceiling, wall or stand."));
        }
    }
    if (options.updateItems && !options.apply) {
        return badArguments(command, "bad_arguments", "--update-items needs --apply.");
    }
    OpenedCatalog opened;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    if (!opened.catalog->asset(options.id)) {
        return failure(command, fail(ErrorCode::NotFound, "There is no asset " + options.id + "."));
    }
    ImportContext importContext;
    if (!makeImportContext(command, context, opened, options.blender, importContext, failed)) {
        return failed;
    }
    const ImportOutcome checked = checkAssetMount(*opened.catalog, importContext, options.id, kind, {}, stopToken(context));
    if (!checked.status.ok()) {
        return failure(command, checked.status);
    }
    AssetMount mount = checked.mount.value_or(AssetMount{});
    Json result = Json::object();
    bool turned = false;
    std::vector<BlenderWarning> warnings = checked.warnings;
    if (options.apply && mountProposesTurn(mount)) {
        const QuarterTurns turns = mount.turns;
        const ImportOutcome outcome = reorientAsset(*opened.catalog, importContext, options.id, turns[0], turns[1], turns[2],
                                                    {}, stopToken(context));
        if (!outcome.status.ok()) {
            return failure(command, outcome.status);
        }
        turned = true;
        if (outcome.mount) mount = *outcome.mount;
        warnings.insert(warnings.end(), outcome.warnings.begin(), outcome.warnings.end());
        Json applied = Json::object();
        applied["x"] = turns[0];
        applied["y"] = turns[1];
        applied["z"] = turns[2];
        result["turns"] = std::move(applied);
        result["thumbnail_failed"] = outcome.thumbnailFailed;
    }
    const auto record = opened.catalog->asset(options.id);
    result["asset"] = record ? assetEntry(*record) : Json(nullptr);
    result["mount"] = mountAnswer(options.id, mount);
    result["turned"] = turned;
    result["mount_preview"] = !turned && !checked.mountPreview.empty() ? Json(pathToUtf8(checked.mountPreview)) : Json(nullptr);
    std::size_t updated = 0;
    if (turned && options.updateItems && record) {
        if (Answer edited = updatePlacedSizes(command, context, options.project, *record, updated); !edited.ok) {
            return edited;
        }
    }
    result["items_updated"] = updated;
    Answer answer = success(command, std::move(result));
    for (const BlenderWarning& warning : warnings) {
        answer.warnings.push_back({warning.code, warning.message});
    }
    return answer;
}

// Turns an asset upright with quarter turns and, with --update-items, gives the placed items the new size.
Answer assetsOrient(const RunContext& context, const OrientOptions& options) {
    const std::string command = "assets orient";
    Answer failed;
    if (!checkIdArgument(command, options.id, failed)) {
        return failed;
    }
    if (refuseEmptyBlender(command, options.blender, failed)) {
        return failed;
    }
    const bool bySides = !options.front.empty() || !options.top.empty();
    int turnX = options.x;
    int turnY = options.y;
    int turnZ = options.z;
    if (bySides) {
        if (options.front.empty() || options.top.empty()) {
            return badArguments(command, "bad_arguments", "--front and --top go together. Give both.");
        }
        if (options.x != 0 || options.y != 0 || options.z != 0) {
            return badArguments(command, "bad_arguments", "Use --front and --top, or --x, --y and --z, not both.");
        }
        const std::optional<MountFace> front = mountFaceFromName(options.front);
        const std::optional<MountFace> top = mountFaceFromName(options.top);
        if (!front || !top) {
            return failure(command, fail(ErrorCode::InvalidValue,
                                         "A side is top, bottom, front, back, left or right, as the model is now."));
        }
        const std::optional<QuarterTurns> found = turnsForFrontAndTop(*front, *top);
        if (!found) {
            return failure(command, fail(ErrorCode::InvalidValue,
                                         "The top must be at a right angle to the front. Pick two different sides that are not opposite."));
        }
        turnX = (*found)[0];
        turnY = (*found)[1];
        turnZ = (*found)[2];
    } else {
        if (!isQuarterTurn(options.x) || !isQuarterTurn(options.y) || !isQuarterTurn(options.z)) {
            return failure(command, fail(ErrorCode::InvalidValue, "Each turn must be 0, 90, 180 or 270 degrees."));
        }
        if (options.x == 0 && options.y == 0 && options.z == 0) {
            return badArguments(command, "bad_arguments", "Give --front and --top, or at least one of --x, --y and --z.");
        }
    }
    OpenedCatalog opened;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    if (!opened.catalog->asset(options.id)) {
        return failure(command, fail(ErrorCode::NotFound, "There is no asset " + options.id + "."));
    }
    if (turnX == 0 && turnY == 0 && turnZ == 0) {
        Json same = Json::object();
        const auto current = opened.catalog->asset(options.id);
        same["asset"] = current ? assetEntry(*current) : Json(nullptr);
        same["turned"] = false;
        same["items_updated"] = 0;
        return success(command, std::move(same));
    }
    ImportContext importContext;
    if (!makeImportContext(command, context, opened, options.blender, importContext, failed)) {
        return failed;
    }
    const ImportOutcome outcome = reorientAsset(*opened.catalog, importContext, options.id, turnX, turnY,
                                                turnZ, {}, stopToken(context));
    if (!outcome.status.ok()) {
        return failure(command, outcome.status);
    }
    const auto record = opened.catalog->asset(options.id);
    Json result = Json::object();
    result["asset"] = record ? assetEntry(*record) : Json(nullptr);
    Json turns = Json::object();
    turns["x"] = turnX;
    turns["y"] = turnY;
    turns["z"] = turnZ;
    result["turns"] = std::move(turns);
    result["turned"] = true;
    result["thumbnail_failed"] = outcome.thumbnailFailed;
    std::size_t updated = 0;
    if (options.updateItems && record) {
        if (Answer edited = updatePlacedSizes(command, context, options.project, *record, updated); !edited.ok) {
            return edited;
        }
    }
    result["items_updated"] = updated;
    Answer answer = success(command, std::move(result));
    for (const BlenderWarning& warning : outcome.warnings) {
        answer.warnings.push_back({warning.code, warning.message});
    }
    return answer;
}

// The importers, with what each reads.
Answer assetsImporters() {
    Json list = Json::array();
    for (const Importer* importer : allImporters()) {
        Json item = Json::object();
        item["id"] = std::string(importer->id());
        item["name"] = std::string(importer->name());
        item["description"] = std::string(importer->description());
        item["suffixes"] = importer->fileSuffixes();
        list.push_back(std::move(item));
    }
    Json result = Json::object();
    result["importers"] = std::move(list);
    return success("assets importers", std::move(result));
}

// The library of an integration command. found is false, and failed stays empty, when none is set and
// allowNone is true.
bool integrationLibrary(const std::string& command, const RunContext& context, const std::string& libraryOption,
                        bool allowNone, MachineSettings& settings, LibraryPaths& paths, bool& found,
                        Answer& failed) {
    found = chooseLibraryFolder(command, context, libraryOption, settings, paths, failed);
    if (found) {
        return true;
    }
    if (allowNone && libraryOption.empty() && failed.code == "no_library") {
        failed = Answer();
        return true;
    }
    return false;
}

// The saved options of the library, or none when there is no library. A broken file is refused.
bool savedOptions(const std::string& command, const LibraryPaths& paths, bool found, Json& saved, Answer& failed) {
    saved = Json::object();
    if (!found) {
        return true;
    }
    const IntegrationOptionsRead read = readIntegrationOptions(paths);
    if (!read.status.ok()) {
        failed = failure(command, read.status);
        return false;
    }
    saved = read.saved;
    return true;
}

// One integration's entry: its state from the report and its options with the saved ones on top.
Json integrationEntry(const Integration& integration, const SetupReport& report, const Json& saved) {
    return integrationToJson(integration, integrationStatus(integration, &report),
                             integrationOptions(integration, saved));
}

// The integration with this id, or null and a not_found answer.
const Integration* integrationOrFail(const std::string& command, const std::string& id, Answer& failed) {
    const Integration* integration = findIntegration(id);
    if (integration == nullptr) {
        failed = failure(command, fail(ErrorCode::NotFound, "There is no integration called " + id + "."));
    }
    return integration;
}

// The entry of one integration for show, set and reset. No add-on probe runs.
Answer integrationAnswer(const std::string& command, const Integration& integration, const LibraryPaths& paths,
                         bool found, const MachineSettings& settings) {
    Json saved;
    Answer failed;
    if (!savedOptions(command, paths, found, saved, failed)) {
        return failed;
    }
    return success(command, integrationEntry(integration, quickSetupCheck(settings, true), saved));
}

// Lists the integrations in order with their state and options.
Answer libraryIntegrations(const RunContext& context, const IntegrationsOptions& options) {
    const std::string command = "library integrations";
    MachineSettings settings;
    LibraryPaths paths;
    bool found = false;
    Answer failed;
    if (!integrationLibrary(command, context, options.library, true, settings, paths, found, failed)) {
        return failed;
    }
    Json saved;
    if (!savedOptions(command, paths, found, saved, failed)) {
        return failed;
    }
    const SettingsLoad loaded = loadSettings();
    if (!loaded.status.ok()) {
        return failure(command, loaded.status);
    }
    SetupCheckOptions check;
    check.blender = blenderOptionPath(context, options.blender);
    check.probeAddons = !options.noAddons;
    check.settingsExist = loaded.exists;
    const SetupReport report = runSetupCheck(loaded.settings, check);
    Json list = Json::array();
    for (const Integration* integration : allIntegrations()) {
        list.push_back(integrationEntry(*integration, report, saved));
    }
    Json result = Json::object();
    result["integrations"] = std::move(list);
    return success(command, std::move(result));
}

// Shows one integration.
Answer integrationShow(const RunContext& context, const IntegrationOptions& options) {
    const std::string command = "library integration show";
    Answer failed;
    const Integration* integration = integrationOrFail(command, options.id, failed);
    if (integration == nullptr) {
        return failed;
    }
    MachineSettings settings;
    LibraryPaths paths;
    bool found = false;
    if (!integrationLibrary(command, context, options.library, true, settings, paths, found, failed)) {
        return failed;
    }
    return integrationAnswer(command, *integration, paths, found, settings);
}

// Saves options for one integration.
Answer integrationSet(const RunContext& context, const IntegrationOptions& options) {
    const std::string command = "library integration set";
    Answer failed;
    const Integration* integration = integrationOrFail(command, options.id, failed);
    if (integration == nullptr) {
        return failed;
    }
    Json changes;
    if (!parseOptionPairs(command, options.optionPairs, changes, failed)) {
        return failed;
    }
    MachineSettings settings;
    LibraryPaths paths;
    bool found = false;
    if (!integrationLibrary(command, context, options.library, false, settings, paths, found, failed)) {
        return failed;
    }
    const Status status = setIntegrationOptions(paths, options.id, changes);
    if (!status.ok()) {
        return failure(command, status);
    }
    return integrationAnswer(command, *integration, paths, true, settings);
}

// Removes the saved options of one integration.
Answer integrationReset(const RunContext& context, const IntegrationOptions& options) {
    const std::string command = "library integration reset";
    Answer failed;
    const Integration* integration = integrationOrFail(command, options.id, failed);
    if (integration == nullptr) {
        return failed;
    }
    MachineSettings settings;
    LibraryPaths paths;
    bool found = false;
    if (!integrationLibrary(command, context, options.library, false, settings, paths, found, failed)) {
        return failed;
    }
    const Status status = resetIntegrationOptions(paths, options.id);
    if (!status.ok()) {
        return failure(command, status);
    }
    return integrationAnswer(command, *integration, paths, true, settings);
}

}

std::vector<CommandSpec> importCommands() {
    CommandSpec import;
    import.words = {"assets", "import"};
    import.description = "Import a model file, a zip, a folder or a BlenderKit address into the library.";
    import.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ImportOptions>();
        addLibraryOption(sub, options->library);
        addBlenderOption(sub, options->blender);
        sub.add_option("path", options->path, "The file, zip or folder to import, or a BlenderKit address.")->type_name("path")->required();
        sub.add_option("--id", options->id, "Id for the asset. Default: made from the file name.")->type_name("id");
        sub.add_option("--name", options->name, "Name for the asset. Default: made from the file name.")
            ->type_name("text");
        sub.add_option("--category", options->categories, "A category id. Repeatable.")->type_name("id");
        sub.add_option("--tag", options->tags, "A tag. Repeatable.")->type_name("tag");
        sub.add_option("--license", options->license, "License id. Default: unknown.")->type_name("id");
        sub.add_option("--scale", options->scale, "Multiply the size of the model. Default: 1.")->type_name("number");
        sub.add_option("--rotate", options->rotate, "Turn the model around the vertical axis. Default: 0.")
            ->type_name("0|90|180|270");
        sub.add_option("--rotate-x", options->rotateX,
                       "Turn the model about the X axis first, for one that lies on its back. Default: 0.")
            ->type_name("0|90|180|270");
        sub.add_option("--rotate-y", options->rotateY, "Turn the model about the Y axis second. Default: 0.")
            ->type_name("0|90|180|270");
        sub.add_option("--bake-size", options->bakeSize,
                       "Pixels across a material map made by baking: 0 follows the largest source image (at least 2048 for a "
                       "procedural material), or a power of two from 256 to 8192. Default: 0.")
            ->type_name("pixels");
        sub.add_flag("--no-surface-bake", options->noSurfaceBake,
                     "Bake over the material's own UV square instead of the model's surface.");
        sub.add_option("--normal", options->normal,
                       "How the model's normal maps are read. directx flips their green. Default: auto.")
            ->type_name("auto|opengl|directx");
        sub.add_flag("--allow-missing-images", options->allowMissingImages,
                     "Go on when an image a material uses cannot be found, giving it a neutral colour and a warning. "
                     "Without it the import stops and names the images.");
        sub.add_flag("--keep-original", options->keepOriginal, "Keep a zip after it was imported.");
        sub.add_flag("--keep-orientation", options->keepOrientation,
                     "Do not turn a ceiling, wall or standing item to its mounting face. The turn is still checked and "
                     "proposed.");
        sub.add_option("--importer", options->importer, "Use this importer instead of the best match.")
            ->type_name("id");
        sub.add_option("--option", options->optionPairs,
                       "An option for the importer, key=value. A dotted key makes nested options. Repeatable.")
            ->type_name("key=value");
        sub.add_flag("--dry-run", options->dryRun, "Show the importer, options and plan. Imports nothing.");
        return [options](const RunContext& context) { return assetsImport(context, *options); };
    };

    CommandSpec orient;
    orient.words = {"assets", "orient"};
    orient.description = "Set which side of an asset is its front and top, or turn it in quarter turns, and optionally update its placed items.";
    orient.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<OrientOptions>();
        addLibraryOption(sub, options->library);
        addBlenderOption(sub, options->blender);
        sub.add_option("id", options->id, "Id of the asset.")->type_name("id")->required();
        sub.add_option("--x", options->x, "Turn about the X axis first, in degrees. Default: 0.")
            ->type_name("0|90|180|270");
        sub.add_option("--y", options->y, "Turn about the Y axis second. Default: 0.")->type_name("0|90|180|270");
        sub.add_option("--z", options->z, "Turn about the vertical axis third. Default: 0.")
            ->type_name("0|90|180|270");
        sub.add_option("--front", options->front,
                       "The side of the model, as it is now, that must become its front.")
            ->type_name("top|bottom|front|back|left|right");
        sub.add_option("--top", options->top,
                       "The side of the model, as it is now, that must become its top. At a right angle to --front.")
            ->type_name("top|bottom|front|back|left|right");
        sub.add_flag("--update-items", options->updateItems,
                     "Give the items of this asset in the project their new size, as one undo step.");
        addProjectOption(sub, options->project);
        return [options](const RunContext& context) { return assetsOrient(context, *options); };
    };

    CommandSpec mount;
    mount.words = {"assets", "mount"};
    mount.description = "Find the face an asset is fixed by, and optionally turn it into place.";
    mount.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<MountOptions>();
        addLibraryOption(sub, options->library);
        addBlenderOption(sub, options->blender);
        sub.add_option("id", options->id, "Id of the asset.")->type_name("id")->required();
        sub.add_option("--kind", options->kind,
                       "How the asset is fixed. Default: what an earlier check found, else what its name, categories and "
                       "tags say.")
            ->type_name("ceiling|wall|stand");
        sub.add_flag("--apply", options->apply, "Turn the asset so its mounting face is in place.");
        sub.add_flag("--update-items", options->updateItems,
                     "With --apply, give the items of this asset in the project their new size, as one undo step.");
        addProjectOption(sub, options->project);
        return [options](const RunContext& context) { return assetsMount(context, *options); };
    };

    CommandSpec inbox;
    inbox.words = {"assets", "inbox"};
    inbox.description = "Import everything waiting in the library's inbox folder.";
    inbox.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<InboxOptions>();
        addLibraryOption(sub, options->library);
        addBlenderOption(sub, options->blender);
        return [options](const RunContext& context) { return assetsInbox(context, *options); };
    };

    CommandSpec rescan;
    rescan.words = {"assets", "rescan"};
    rescan.description = "Rebuild the asset index from the folders on disk and measure assets that changed.";
    rescan.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RescanOptions>();
        addLibraryOption(sub, options->library);
        addBlenderOption(sub, options->blender);
        sub.add_flag("--no-blender", options->noBlender, "List changed assets without measuring them again.");
        return [options](const RunContext& context) { return assetsRescan(context, *options); };
    };

    CommandSpec thumbnail;
    thumbnail.words = {"assets", "thumbnail"};
    thumbnail.description = "Measure an asset again and render a new thumbnail.";
    thumbnail.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ThumbnailOptions>();
        addLibraryOption(sub, options->library);
        addBlenderOption(sub, options->blender);
        sub.add_option("id", options->id, "Id of the asset.")->type_name("id")->required();
        sub.add_flag("--allow-missing-images", options->allowMissingImages,
                     "Go on when an image cannot be found, giving it a neutral value and a warning. Without it the "
                     "refresh stops and names the images.");
        return [options](const RunContext& context) { return assetsThumbnail(context, *options); };
    };

    CommandSpec importers;
    importers.words = {"assets", "importers"};
    importers.description = "List the ways an asset can be imported.";
    importers.setup = [](CLI::App&) -> Handler {
        return [](const RunContext&) { return assetsImporters(); };
    };

    CommandSpec integrations;
    integrations.words = {"library", "integrations"};
    integrations.description = "List the sources assets and materials come from, with their state and options.";
    integrations.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<IntegrationsOptions>();
        addLibraryOption(sub, options->library);
        addBlenderOption(sub, options->blender);
        sub.add_flag("--no-addons", options->noAddons, "Do not ask Blender about its add-ons.");
        return [options](const RunContext& context) { return libraryIntegrations(context, *options); };
    };

    CommandSpec show;
    show.words = {"library", "integration", "show"};
    show.description = "Show one integration with its options.";
    show.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<IntegrationOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the integration.")->type_name("id")->required();
        return [options](const RunContext& context) { return integrationShow(context, *options); };
    };

    CommandSpec set;
    set.words = {"library", "integration", "set"};
    set.description = "Save options for an integration. They apply to every import from it.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<IntegrationOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the integration.")->type_name("id")->required();
        sub.add_option("--option", options->optionPairs, "An option to save, key=value. Repeatable.")
            ->type_name("key=value")
            ->required();
        return [options](const RunContext& context) { return integrationSet(context, *options); };
    };

    CommandSpec reset;
    reset.words = {"library", "integration", "reset"};
    reset.description = "Remove the saved options of an integration, so its defaults apply.";
    reset.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<IntegrationOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the integration.")->type_name("id")->required();
        return [options](const RunContext& context) { return integrationReset(context, *options); };
    };

    return {import, orient, mount, inbox, rescan, thumbnail, importers, integrations, show, set, reset};
}

}

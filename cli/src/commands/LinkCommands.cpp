#include "../CatalogCommon.h"
#include "../Common.h"
#include "../EngineOption.h"
#include "../LinkCommon.h"
#include "../SessionKeeper.h"

#include <plynth/core/Blender.h>
#include <plynth/core/EngineLink.h>
#include <plynth/core/LiveLink.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/ExportJob.h>
#include <plynth/core/Settings.h>
#include <plynth/core/UnrealConnection.h>
#include <plynth/core/UnrealLink.h>
#include <plynth/core/UnrealPlugin.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace plynth::cli {

namespace {

struct LinkArgs {
    std::string project;
    std::string engine;
    std::string library;
    std::string editor;
    std::string screenshot;
    std::string swapProbe;
    std::string part;
    std::string what;
    std::string only;
    std::string sendSet;
    std::string autoSync;
    std::string liveSync;
    std::string splitInterior;
    std::string exteriorVersion;
    std::string shellOnly;
    bool force = false;
    bool noReuse = false;
    bool selfCheck = false;
    bool quiet = false;
    bool withFolder = false;
    bool yes = false;
    std::string packMaterials;
    std::string grouped;
    std::string kit;
    std::string gameplay;
    std::string starterLevel;
    std::string sync;
    std::string atlas;
    std::string trimSheets;
    std::string bakeWear;
    std::optional<std::string> doorClass;
    std::optional<std::string> windowClass;
    std::optional<std::string> lightClass;
    std::string spatiallyLoaded;
    std::optional<std::string> hlodLayer;
    std::optional<std::string> buildingType;
    std::string tint;
    std::string wear;
    std::string dirt;
    std::string random;
    std::string copy;
    std::string copyClear;
    std::string farGlass;
    std::string fakeInteriors;
    std::string interiorsFolder;
    std::string nanite;
    std::string lods;
    std::string cheapSmallProps;
    std::string mergeParts;
    std::string lightDistance;
    std::string openings;
    std::string openingsRadius;
    std::string packedLevel;
    std::string interiorFloors;
    std::string lightScale;
    std::string shadowsPerRoom;
    std::string lightShadows;
    std::string uproject;
    std::string pluginAction;
};

// Writes one progress line of a link run: {"progress": {"stage", "step", "index", "count", "message"}}.
void writeLinkProgress(std::ostream& out, const std::string& stage, const BlenderProgress& step,
                       const std::string& message) {
    Json inner = Json::object();
    inner["stage"] = stage;
    inner["step"] = step.step;
    inner["index"] = step.index;
    inner["count"] = step.count;
    inner["message"] = message;
    Json line = Json::object();
    line["progress"] = std::move(inner);
    out << line.dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
    out.flush();
}

// Makes the progress function of a link run. Each stage gets one line, and each Blender step of the prepare
// stage one more, and so does the moment the building is in the engine before its furniture. prefix goes in front
// of the stage names, so the sync after a build can tell its lines apart.
std::function<void(const EngineLinkProgress&)> linkProgress(std::ostream* out, const std::string& prefix) {
    if (out == nullptr) {
        return {};
    }
    auto last = std::make_shared<std::optional<EngineLinkStage>>();
    return [out, prefix, last](const EngineLinkProgress& step) {
        const std::string stage = prefix + std::string(engineLinkStageName(step.stage));
        if (step.stage == EngineLinkStage::Preparing && step.blender.index >= 1) {
            writeLinkProgress(*out, stage, step.blender, step.blender.message);
        } else if (!*last || **last != step.stage || step.buildingShown) {
            writeLinkProgress(*out, stage, BlenderProgress{}, step.message);
        }
        *last = step.stage;
    };
}

// A folder as text that compares equal for the same folder, whatever its slashes, case or final slash.
std::string folderKey(const std::filesystem::path& folder) {
    std::string text = pathToUtf8(folder.lexically_normal());
    for (char& c : text) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    while (!text.empty() && text.back() == '/') {
        text.pop_back();
    }
    return text;
}

// A stored target as JSON, or null when there is none.
Json targetJson(const std::optional<EngineTarget>& target) {
    if (!target) {
        return nullptr;
    }
    Json json = Json::object();
    json["project_name"] = target->projectName;
    json["project_root"] = pathToUtf8(target->projectRoot);
    json["engine_version"] = target->engineVersion;
    return json;
}

// A link's settings for a project: the two choices, the kit and gameplay switches, the sync and the target. The six
// shared export choices (atlas, trim sheets, wear, rooms, outside only version and shell only) belong to the project, not to the
// link, and are shown here so the answer keeps the keys it always had.
Json settingsJson(const EngineLinkOptions& options, const SharedExportOptions& shared, const Project& project) {
    Json json = Json::object();
    json["pack_materials"] = options.packMaterials;
    json["grouped"] = options.grouped ? Json(*options.grouped) : Json(nullptr);
    json["grouped_now"] = linkGrouped(options, project);
    json["kit"] = options.kit;
    json["gameplay"] = options.gameplay;
    json["starter_level"] = options.starterLevel;
    json["sync_after_build"] = options.syncAfterBuild;
    json["atlas"] = shared.atlas;
    json["trim_sheets"] = shared.trimSheets;
    json["bake_wear"] = shared.bakeWear;
    json["auto_sync"] = options.syncAfterBuild;
    json["live_sync"] = options.liveSync;
    json["send"] = engineSendSetNames(options.send);
    json["split_interior"] = shared.splitInterior;
    json["exterior_version"] = shared.exteriorVersion;
    json["shell_only"] = shared.shellOnly;
    const auto textOrNull = [](const std::string& text) { return text.empty() ? Json(nullptr) : Json(text); };
    json["door_class"] = textOrNull(options.doorClass);
    json["window_class"] = textOrNull(options.windowClass);
    json["light_class"] = textOrNull(options.lightClass);
    json["spatially_loaded"] = options.spatiallyLoaded;
    json["hlod_layer"] = textOrNull(options.hlodLayer);
    json["building_type"] = textOrNull(options.buildingType);
    json["variation"] = engineVariationToJson(options.variation);
    Json copies = Json::object();
    for (const auto& [label, variation] : options.copyVariations) copies[label] = engineVariationToJson(variation);
    json["copy_variations"] = std::move(copies);
    json["far_glass_distance"] = options.farGlassDistance;
    json["far_version"] = project.settings.budget.farProxy.enabledFor(true);
    json["fake_interiors"] = options.fakeInteriors;
    json["interiors_folder"] = options.interiorsFolder.empty() ? Json(nullptr) : Json(options.interiorsFolder);
    json["nanite"] = options.nanite;
    json["lods"] = options.lods;
    json["cheap_small_props"] = options.cheapSmallProps;
    json["merge_parts"] = options.mergeParts;
    json["light_distance"] = options.lightDistance;
    json["openings"] = options.openingsNear ? "near" : "always";
    json["openings_radius"] = options.openingsRadius;
    json["packed_level"] = options.packedLevel;
    json["interior_floors"] = options.interiorFloors;
    json["light_scale"] = options.lightScale ? Json(*options.lightScale) : Json("auto");
    json["shadows_per_room"] = options.shadowsPerRoom;
    json["light_shadows"] = options.allShadows ? "all" : "room";
    json["target"] = targetJson(options.target);
    return json;
}

// One editor that answered, and whether it has the project this building is linked to open.
Json editorJson(const EngineEditor& editor, const std::optional<EngineTarget>& target) {
    Json json = Json::object();
    json["id"] = editor.id;
    json["project_name"] = editor.target.projectName;
    json["project_root"] = pathToUtf8(editor.target.projectRoot);
    json["engine_version"] = editor.target.engineVersion;
    json["user"] = editor.user;
    json["machine"] = editor.machine;
    json["is_target"] = target && !target->projectRoot.empty() && !editor.target.projectRoot.empty() &&
                        folderKey(target->projectRoot) == folderKey(editor.target.projectRoot);
    return json;
}

// Reads the export options of a project, filling failed when the file cannot be read.
bool readOptions(const std::string& command, const std::filesystem::path& folder, ExportOptions& options,
                 Answer& failed) {
    const ExportOptionsRead read = readExportOptions(folder);
    if (!read.status.ok()) {
        failed = failure(command, read.status);
        return false;
    }
    options = read.options;
    return true;
}

// Lists the engine links, with this project's settings for each when the folder holds a project.
Answer linkList(const RunContext& context, const LinkArgs& args) {
    const std::string command = "link list";
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    std::optional<Project> project;
    ExportOptions options;
    if (!args.project.empty() || isProjectFolder(folder)) {
        Document document;
        Answer failed;
        if (!openProject(command, folder, document, failed, true) || !readOptions(command, folder, options, failed)) {
            return failed;
        }
        project = document.project();
    }
    Json links = Json::array();
    for (const EngineLink* link : allEngineLinks()) {
        Json entry = Json::object();
        entry["id"] = std::string(link->id());
        entry["name"] = std::string(link->name());
        entry["description"] = std::string(link->description());
        entry["profile"] = std::string(exportProfileName(link->profile()));
        entry["settings"] = project ? settingsJson(engineLinkOptions(options, link->id()), options.shared, *project) : Json(nullptr);
        links.push_back(std::move(entry));
    }
    Json result = Json::object();
    result["links"] = std::move(links);
    return success(command, std::move(result));
}

// Shows the editors that answered, the stored settings and target, and the last report of one link.
Answer linkStatus(const EngineLink& link, const RunContext& context, const LinkArgs& args) {
    const std::string id(link.id());
    const std::string command = "link " + id + " status";
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    Answer failed;
    ExportOptions stored;
    if (!openProject(command, folder, document, failed, true) || !readOptions(command, folder, stored, failed)) {
        return failed;
    }
    const EngineLinkOptions options = engineLinkOptions(stored, id);
    const EngineEditorSearch search = link.findEditors(kSendEditorWait, stopToken(context));
    if (search.status.code == ErrorCode::Cancelled) {
        return failure(command, search.status);
    }
    Json editors = Json::array();
    bool targetOpen = false;
    for (const EngineEditor& editor : search.editors) {
        Json entry = editorJson(editor, options.target);
        targetOpen = targetOpen || entry["is_target"].get<bool>();
        editors.push_back(std::move(entry));
    }
    Json lastReport = nullptr;
    Json reportProblem = nullptr;
    const EngineLinkReportRead read = readEngineLinkReport(folder, id);
    if (read.status.ok()) {
        lastReport = engineLinkReportToJson(read.report);
    } else if (read.status.code != ErrorCode::NotFound) {
        reportProblem = read.status.message;
    }
    Json result = Json::object();
    result["link"] = id;
    result["name"] = std::string(link.name());
    result["settings"] = settingsJson(options, stored.shared, document.project());
    result["editors"] = std::move(editors);
    result["search_problem"] = search.status.ok() ? Json(nullptr) : Json(search.status.message);
    result["target_open"] = targetOpen;
    result["last_report"] = std::move(lastReport);
    result["report_problem"] = std::move(reportProblem);
    return success(command, std::move(result));
}

// The send set a list such as "shell,props" names. Nothing for an unknown name or an empty list.
std::optional<EngineSendSet> parseSendNames(const std::string& list) {
    return engineSendSetFromNames(splitSendNames(list));
}

// Reads an on or off value. Empty when the option was not given.
std::optional<bool> onOff(const std::string& value) {
    if (value.empty()) {
        return std::nullopt;
    }
    return value == "on";
}

// Sends the last build to the open editor through the link: the link's export, then the import in the editor. For a
// sync it is the same run with the stored target and the stored parts, and it needs a send first.
Answer sendOrSync(const EngineLink& link, const RunContext& context, const LinkArgs& args, bool sync) {
    const std::string id(link.id());
    const std::string command = "link " + id + (sync ? " sync" : " send");
    if (!args.screenshot.empty() && !args.selfCheck) {
        return badArguments(command, "bad_arguments", "--screenshot needs --self-check.");
    }
    if (!args.swapProbe.empty() && !args.selfCheck) {
        return badArguments(command, "bad_arguments", "--swap-probe needs --self-check.");
    }
    if (!args.what.empty() && !args.part.empty()) {
        return badArguments(command, "bad_arguments", "Give --what or the older --part, not both.");
    }
    std::optional<EngineSendPart> part;
    if (!args.part.empty()) {
        part = engineSendPartFromName(args.part);
        if (!part) {
            return badArguments(command, "bad_arguments", "--part must be shell, parts or all.");
        }
    }
    std::optional<EngineSendSet> what;
    if (!args.what.empty()) {
        what = parseSendNames(args.what);
        if (!what) {
            return badArguments(command, "bad_arguments",
                                "--what is a list of shell, openings and props, for example shell,openings.");
        }
    }
    Answer failed;
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    if (sync) {
        ExportOptions stored;
        if (!readOptions(command, folder, stored, failed)) {
            return failed;
        }
        if (!engineLinkOptions(stored, id).target) {
            return failure(command, fail(ErrorCode::NotFound, "This building is not linked to " + std::string(link.name()) +
                                                                  " yet. Run \"plynth link " + id + " send\" once first."));
        }
    }
    const SettingsLoad loaded = loadSettings();
    if (!loaded.status.ok()) {
        return failure(command, loaded.status);
    }
    if (refuseEngine(command, args.engine, failed)) {
        return failed;
    }

    EngineLinkRequest request;
    request.projectFolder = folder;
    request.project = document.project();
    request.link = id;
    if (!linkLibrary(command, context, args.library, request.library, failed)) {
        return failed;
    }
    request.settings.force = args.force;
    request.reuse = !args.noReuse;
    request.editor = args.editor;
    request.selfCheck = args.selfCheck;
    request.swapProbe = args.swapProbe;
    request.shellOnly = onOff(args.shellOnly);
    if (part) {
        request.part = *part;
    }
    request.send = what;
    if (!args.screenshot.empty()) {
        request.screenshot = userPath(context, args.screenshot);
    }

    const SessionKeeper keeper(folder);
    const EngineLinkReport report =
        runEngineLink(request, linkProgress(args.quiet ? nullptr : context.progress, ""), stopToken(context));
    if (!report.status.ok()) {
        return failure(command, report.status);
    }
    Answer answer = success(command, engineLinkReportToJson(report));
    if (part) {
        answer.warnings.push_back({"flag_renamed", "--part is the older form of --what and stays for one more release. "
                                                   "--part shell is --what shell, --part parts is --what openings,props, "
                                                   "--part all is --what shell,openings,props."});
    }
    for (const EngineCheckResult& check : report.checks) {
        if (check.status == "fail") {
            answer.warnings.push_back({"check_failed", "The check '" + check.id + "' failed in " +
                                                           std::string(link.name()) + ": " + check.message});
        } else if (check.id == "materials_compile" && check.status == "warning") {
            answer.warnings.push_back({"materials_broken", check.message});
        }
    }
    // The send exported the building first; its report holds the budget measure.
    const ExportReportRead exported = readExportReport(folder);
    if (exported.status.ok()) {
        addBudgetToAnswer(answer, exported.report);
    }
    for (const EngineSlotResult& slot : report.userSlots) {
        if (slot.state == "gone") {
            answer.warnings.push_back({"user_slot_gone", "The slot " + slot.slot + " is no longer in the building, so "
                                                         "the material you put on it in " + std::string(link.name()) +
                                                         " (" + slot.material + ") is not used."});
        }
    }
    return answer;
}

// Sends the building: the first send links it to the open editor's project.
Answer linkSend(const EngineLink& link, const RunContext& context, const LinkArgs& args) {
    return sendOrSync(link, context, args, false);
}

// Sends only what changed to the linked project, with the send set stored for the project.
Answer linkSync(const EngineLink& link, const RunContext& context, const LinkArgs& args) {
    return sendOrSync(link, context, args, true);
}

// Brings moved, turned, removed and repeated items, moved lights, new paint and changed walls, windows and doors straight into
// the open editor, with no build.
Answer linkLive(const EngineLink& link, const RunContext& context, const LinkArgs& args) {
    const std::string id(link.id());
    const std::string command = "link " + id + " live";
    Answer failed;
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    std::optional<LibraryPaths> library;
    if (!linkLibrary(command, context, args.library, library, failed)) {
        return failed;
    }
    const LiveReport report = runLiveLink(folder, id, document.project(), stopToken(context), library);
    if (!report.status.ok()) {
        return failure(command, report.status);
    }
    Json result = Json::object();
    result["link"] = id;
    result["changed"] = report.changed;
    result["needs_build"] = report.needsBuild;
    result["skipped"] = report.skipped;
    result["message"] = report.message;
    result["ms"] = report.ms;
    Answer answer = success(command, std::move(result));
    if (report.needsBuild && !report.skipped) {
        const std::string run = " Run \"plynth build\" and \"plynth link " + id + " sync\" to bring ";
        answer.warnings.push_back(
            {"needs_build", report.onlyFar
                                ? "The change shows, but the building seen from far away keeps its old look." + run + "it up to date."
                                : (report.waits.empty() ? std::string("Some changes do not go live.") : report.waits) + run + "them to " + std::string(link.name()) + "."});
    }
    return answer;
}

// Changes the link's settings that were given and answers with all of them.
// Reads a plain number from text such as "0.25". Nullopt when it is not one.
std::optional<double> numberOf(const std::string& text) {
    double value = 0.0;
    const char* end = text.data() + text.size();
    const auto [stop, error] = std::from_chars(text.data(), end, value);
    if (text.empty() || error != std::errc() || stop != end) return std::nullopt;
    return value;
}

// Applies the variation flags --tint, --wear, --dirt and --random to a variation. Returns the problem as a sentence,
// empty when every given flag was good.
std::string applyVariation(const LinkArgs& args, EngineVariation& variation) {
    if (!args.tint.empty()) {
        std::vector<double> parts;
        std::size_t start = 0;
        while (start <= args.tint.size()) {
            const std::size_t comma = args.tint.find(',', start);
            const std::string piece = args.tint.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
            const auto value = numberOf(piece);
            if (!value || *value < 0.0 || *value > kEngineTintLimit) parts.push_back(-1.0);
            else parts.push_back(*value);
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
        if (parts.size() != 3 || std::any_of(parts.begin(), parts.end(), [](double v) { return v < 0.0; })) {
            return "--tint is three numbers from 0 to 4 for red, green and blue, for example 1,0.95,0.9. 1,1,1 "
                   "changes nothing.";
        }
        variation.tint = {parts[0], parts[1], parts[2]};
    }
    for (const auto& [flag, text, field] : {std::tuple<const char*, const std::string*, double*>{"--wear", &args.wear, &variation.wear},
                                            std::tuple<const char*, const std::string*, double*>{"--dirt", &args.dirt, &variation.dirt},
                                            std::tuple<const char*, const std::string*, double*>{"--random", &args.random, &variation.random}}) {
        if (text->empty()) continue;
        const auto value = numberOf(*text);
        if (!value || *value < 0.0 || *value > 1.0) return std::string(flag) + " is a number from 0 (none) to 1 (full).";
        *field = *value;
    }
    return {};
}

// Changes a link's settings for the project: the switches, the send set, the variation of the Blueprint or of one
// placed copy, the far glass, the fake interiors, the draw cost switches and how doors and windows reach the game.
Answer linkSet(const EngineLink& link, const RunContext& context, const LinkArgs& args) {
    const std::string id(link.id());
    const std::string command = "link " + id + " set";
    const bool gameSettings = args.doorClass || args.windowClass || args.lightClass || !args.spatiallyLoaded.empty() ||
                              args.hlodLayer || args.buildingType;
    if (args.packMaterials.empty() && args.grouped.empty() && args.kit.empty() && args.gameplay.empty() &&
        args.starterLevel.empty() && args.sync.empty() && args.autoSync.empty() && args.liveSync.empty() && args.sendSet.empty() && args.atlas.empty() &&
        args.trimSheets.empty() && args.bakeWear.empty() && args.splitInterior.empty() && args.exteriorVersion.empty() && args.shellOnly.empty() && !gameSettings &&
        args.tint.empty() && args.wear.empty() && args.dirt.empty() && args.random.empty() && args.copyClear.empty() &&
        args.farGlass.empty() && args.fakeInteriors.empty() && args.interiorsFolder.empty() && args.nanite.empty() &&
        args.lods.empty() && args.cheapSmallProps.empty() && args.mergeParts.empty() && args.lightDistance.empty() && args.openings.empty() &&
        args.openingsRadius.empty() && args.packedLevel.empty() && args.interiorFloors.empty() && args.lightScale.empty() && args.shadowsPerRoom.empty() &&
        args.lightShadows.empty()) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --pack-materials, --kit, --gameplay, --starter-level, --auto-sync, --live-sync, --send, --atlas, "
                            "--trim-sheets, --bake-wear, --split-interior, --exterior-version, --shell-only, --door-class, --window-class, "
                            "--light-class, --spatially-loaded, --hlod-layer, --building-type, --tint, --wear, --dirt, --random, "
                            "--copy-clear, --far-glass, --fake-interiors, --interiors-folder, --nanite, --lods, "
                            "--cheap-small-props, --merge-parts, --light-distance, --openings, --openings-radius, --packed-level, "
                            "--interior-floors, --light-scale, --shadows-per-room or --light-shadows.");
    }
    for (const auto& [flag, value] : {std::pair{"--door-class", &args.doorClass}, std::pair{"--window-class", &args.windowClass},
                                      std::pair{"--light-class", &args.lightClass}, std::pair{"--hlod-layer", &args.hlodLayer}}) {
        if (*value && !(*value)->empty() && **value != "none" && !isUnrealContentPath(**value)) {
            return badArguments(command, "bad_arguments",
                                std::string(flag) + " takes an Unreal path such as /Game/Gameplay/BP_MyDoor, or none for "
                                "Plynth's own.");
        }
    }
    if (args.buildingType && !args.buildingType->empty() && *args.buildingType != "none" && !isBuildingType(*args.buildingType)) {
        return badArguments(command, "bad_arguments",
                            "--building-type takes up to 40 letters, digits, spaces, _ or -, starting with a letter or "
                            "digit, for example House or \"Corner shop\", or none.");
    }
    const bool varies = !args.tint.empty() || !args.wear.empty() || !args.dirt.empty() || !args.random.empty();
    if (!args.copy.empty() && !varies) {
        return badArguments(command, "bad_arguments",
                            "--copy names the placed copy that --tint, --wear, --dirt or --random change. Give at least one of them.");
    }
    if (args.copy.size() > 255 || args.copyClear.size() > 255) {
        return badArguments(command, "bad_arguments", "A placed copy's name is at most 255 characters.");
    }
    std::optional<double> farGlass;
    if (args.farGlass == "off") farGlass = 0.0;
    else if (args.farGlass == "on") farGlass = kDefaultFarGlassDistance;
    else if (!args.farGlass.empty()) {
        farGlass = numberOf(args.farGlass);
        if (!farGlass || *farGlass <= 0.0 || *farGlass > 100000.0) {
            return badArguments(command, "bad_arguments",
                                "--far-glass is a distance in metres above 0, or on (60 m) or off.");
        }
    }
    std::optional<double> lightDistance;
    if (args.lightDistance == "off") lightDistance = 0.0;
    else if (!args.lightDistance.empty()) {
        lightDistance = numberOf(args.lightDistance);
        if (!lightDistance || *lightDistance <= 0.0 || *lightDistance > kMaxLightDistance) {
            return badArguments(command, "bad_arguments",
                                "--light-distance is a distance in metres above 0 and up to 10000, or off for lights that "
                                "never fade out.");
        }
    }
    std::optional<double> openingsRadius;
    if (!args.openingsRadius.empty()) {
        openingsRadius = numberOf(args.openingsRadius);
        if (!openingsRadius || *openingsRadius <= 0.0 || *openingsRadius > kMaxOpeningsRadius) {
            return badArguments(command, "bad_arguments",
                                "--openings-radius is a distance in metres above 0 and up to 10000.");
        }
    }
    std::optional<double> lightScale;
    if (!args.lightScale.empty() && args.lightScale != "auto") {
        lightScale = numberOf(args.lightScale);
        if (!lightScale || *lightScale <= 0.0 || *lightScale > kMaxLightScale) {
            return badArguments(command, "bad_arguments",
                                "--light-scale is auto (lights follow the level's sun or moon) or a number above 0 and up "
                                "to 100 that multiplies the real lumens of every light, for example 0.005.");
        }
    }
    std::optional<int> shadowsPerRoom;
    if (!args.shadowsPerRoom.empty()) {
        const auto value = numberOf(args.shadowsPerRoom);
        if (!value || *value < 0.0 || *value > kMaxShadowsPerRoom || *value != std::floor(*value)) {
            return badArguments(command, "bad_arguments",
                                "--shadows-per-room is a whole number from 0 to 16: how many lights in one room cast "
                                "shadows, the room's main light first. Default 1.");
        }
        shadowsPerRoom = static_cast<int>(*value);
    }
    std::string interiorsFolder;
    if (!args.interiorsFolder.empty() && args.interiorsFolder != "rooms") {
        std::error_code missing;
        const std::filesystem::path picked = (context.currentFolder / pathFromUtf8(args.interiorsFolder)).lexically_normal();
        if (!std::filesystem::is_directory(picked, missing)) {
            return failure(command, fail(ErrorCode::NotFound, "The room pictures folder " + args.interiorsFolder +
                                                                  " does not exist. Give a folder of PNG or JPEG room pictures, or rooms."));
        }
        interiorsFolder = pathToUtf8(picked);
    }
    if (!args.sync.empty() && !args.autoSync.empty()) {
        return badArguments(command, "bad_arguments", "Give --auto-sync or the older --sync, not both.");
    }
    if (!args.grouped.empty() && id == kUnrealLinkId) {
        return failure(command, fail(ErrorCode::InvalidValue,
                                     "Unreal Engine keeps the building's groups as parts of one Blueprint, so there is no "
                                     "grouped switch for it. Choose what to send with --send shell,openings,props."));
    }
    std::optional<EngineSendSet> sendSet;
    if (!args.sendSet.empty()) {
        sendSet = parseSendNames(args.sendSet);
        if (!sendSet) {
            return badArguments(command, "bad_arguments",
                                "--send is a list of shell, openings and props, for example shell,openings. Leave out "
                                "nothing you want to send.");
        }
    }
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    Answer failed;
    ExportOptions stored;
    if (!openProject(command, folder, document, failed, false) || !readOptions(command, folder, stored, failed)) {
        return failed;
    }
    const std::vector<std::filesystem::path> kept = backupFiles(folder);
    EngineLinkOptions options = engineLinkOptions(stored, id);
    if (const auto value = onOff(args.packMaterials)) {
        options.packMaterials = *value;
    }
    if (args.grouped == "auto") {
        options.grouped.reset();
    } else if (const auto value = onOff(args.grouped)) {
        options.grouped = *value;
    }
    if (const auto value = onOff(args.kit)) {
        options.kit = *value;
    }
    if (const auto value = onOff(args.gameplay)) {
        options.gameplay = *value;
    }
    if (const auto value = onOff(args.starterLevel)) {
        options.starterLevel = *value;
    }
    if (const auto value = onOff(args.sync)) {
        options.syncAfterBuild = *value;
    }
    const bool sharedGiven = !args.atlas.empty() || !args.trimSheets.empty() || !args.bakeWear.empty() ||
                             !args.splitInterior.empty() || !args.exteriorVersion.empty() || !args.shellOnly.empty();
    if (const auto value = onOff(args.atlas)) {
        stored.shared.atlas = *value;
    }
    if (const auto value = onOff(args.trimSheets)) {
        stored.shared.trimSheets = *value;
    }
    if (const auto value = onOff(args.bakeWear)) {
        stored.shared.bakeWear = *value;
    }
    if (const auto value = onOff(args.liveSync)) {
        options.liveSync = *value;
    }
    if (const auto value = onOff(args.autoSync)) {
        options.syncAfterBuild = *value;
    }
    if (sendSet) {
        options.send = *sendSet;
    }
    if (const auto value = onOff(args.splitInterior)) {
        stored.shared.splitInterior = *value;
    }
    if (const auto value = onOff(args.exteriorVersion)) {
        stored.shared.exteriorVersion = *value;
    }
    if (const auto value = onOff(args.shellOnly)) {
        stored.shared.shellOnly = *value;
    }
    const auto chosen = [](const std::optional<std::string>& value, std::string& out) {
        if (value) out = *value == "none" ? std::string() : *value;
    };
    chosen(args.doorClass, options.doorClass);
    chosen(args.windowClass, options.windowClass);
    chosen(args.lightClass, options.lightClass);
    chosen(args.hlodLayer, options.hlodLayer);
    chosen(args.buildingType, options.buildingType);
    if (const auto value = onOff(args.spatiallyLoaded)) {
        options.spatiallyLoaded = *value;
    }
    if (varies) {
        EngineVariation& variation = args.copy.empty() ? options.variation : options.copyVariations[args.copy];
        if (const std::string problem = applyVariation(args, variation); !problem.empty()) {
            return badArguments(command, "bad_arguments", problem);
        }
    }
    if (!args.copyClear.empty() && options.copyVariations.erase(args.copyClear) == 0) {
        return failure(command, fail(ErrorCode::NotFound, "No placed copy named " + args.copyClear + " has its own variation."));
    }
    if (farGlass) {
        options.farGlassDistance = *farGlass;
    }
    if (const auto value = onOff(args.fakeInteriors)) {
        options.fakeInteriors = *value;
    }
    if (args.interiorsFolder == "rooms") {
        options.interiorsFolder.clear();
    } else if (!interiorsFolder.empty()) {
        options.interiorsFolder = interiorsFolder;
    }
    if (const auto value = onOff(args.nanite)) {
        options.nanite = *value;
    }
    if (const auto value = onOff(args.lods)) {
        options.lods = *value;
    }
    if (const auto value = onOff(args.cheapSmallProps)) {
        options.cheapSmallProps = *value;
    }
    if (const auto value = onOff(args.mergeParts)) {
        options.mergeParts = *value;
    }
    if (lightDistance) {
        options.lightDistance = *lightDistance;
    }
    if (!args.openings.empty()) {
        options.openingsNear = args.openings == "near";
    }
    if (openingsRadius) {
        options.openingsRadius = *openingsRadius;
    }
    if (const auto value = onOff(args.packedLevel)) {
        options.packedLevel = *value;
    }
    if (const auto value = onOff(args.interiorFloors)) {
        options.interiorFloors = *value;
    }
    if (args.lightScale == "auto") {
        options.lightScale.reset();
    } else if (lightScale) {
        options.lightScale = *lightScale;
    }
    if (shadowsPerRoom) {
        options.shadowsPerRoom = *shadowsPerRoom;
    }
    if (!args.lightShadows.empty()) {
        options.allShadows = args.lightShadows == "all";
    }
    stored.links[id] = options;
    if (const Status written = writeExportOptions(folder, stored); !written.ok()) {
        return failure(command, written);
    }
    Json result = Json::object();
    result["link"] = id;
    result["settings"] = settingsJson(options, stored.shared, document.project());
    if (sharedGiven) {
        result["note"] = "The atlas, trim sheet, wear, rooms and outside only version choices belong to the whole project, not "
                         "to this link. They were saved as shared export choices and apply to every export and every send. "
                         "'export options set' changes the same choices.";
    }
    Answer answer = success(command, std::move(result));
    if (!args.sync.empty()) {
        answer.warnings.push_back({"flag_renamed", "--sync is the older form of --auto-sync and stays for one more release."});
    }
    addNewBackups(answer, folder, kept);
    return answer;
}

// Forgets the editor project the building is linked to, so builds no longer update it.
Answer linkUnlink(const EngineLink& link, const RunContext& context, const LinkArgs& args) {
    const std::string id(link.id());
    const std::string command = "link " + id + " unlink";
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    Answer failed;
    ExportOptions stored;
    if (!openProject(command, folder, document, failed, false) || !readOptions(command, folder, stored, failed)) {
        return failed;
    }
    const std::optional<EngineTarget> before = engineLinkOptions(stored, id).target;
    const std::vector<std::filesystem::path> kept = backupFiles(folder);
    if (const Status status = unlinkEngine(folder, id); !status.ok()) {
        return failure(command, status);
    }
    if (!readOptions(command, folder, stored, failed)) {
        return failed;
    }
    Json result = Json::object();
    result["link"] = id;
    result["unlinked"] = before.has_value();
    result["target"] = targetJson(before);
    result["settings"] = settingsJson(engineLinkOptions(stored, id), stored.shared, document.project());
    Answer answer = success(command, std::move(result));
    addNewBackups(answer, folder, kept);
    return answer;
}

// Takes the building out of the open editor: its placed copies, and with --with-folder its content folder and the
// shared kit pieces nothing else uses. Then the building is no longer linked, so builds stop updating the editor.
Answer linkRemove(const EngineLink& link, const RunContext& context, const LinkArgs& args) {
    const std::string id(link.id());
    const std::string name(link.name());
    const std::string command = "link " + id + " remove";
    if (args.withFolder && !args.yes) {
        return badArguments(command, "bad_arguments",
                            "--with-folder deletes the building's Blueprint, meshes, materials and textures in " + name +
                                " and cannot be undone. Add --yes to confirm.");
    }
    if (!args.screenshot.empty() && !args.selfCheck) {
        return badArguments(command, "bad_arguments", "--screenshot needs --self-check.");
    }
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    EngineLinkRequest request;
    request.projectFolder = folder;
    request.project = document.project();
    request.link = id;
    request.editor = args.editor;
    request.action = EngineAction::Remove;
    request.removeFolder = args.withFolder;
    request.selfCheck = args.selfCheck;
    if (!args.screenshot.empty()) {
        request.screenshot = userPath(context, args.screenshot);
    }
    const SessionKeeper keeper(folder);
    const EngineLinkReport report =
        runEngineLink(request, linkProgress(args.quiet ? nullptr : context.progress, ""), stopToken(context));
    if (!report.status.ok()) {
        return failure(command, report.status);
    }
    Answer answer = success(command, engineLinkReportToJson(report));
    if (!report.usedElsewhere.empty()) {
        std::string users;
        for (const std::string& user : report.usedElsewhere) {
            users += (users.empty() ? "" : ", ") + user;
        }
        answer.warnings.push_back({"kept_in_use", "Some of the building's assets were kept in " + name +
                                                      " because these still use them: " + users + "."});
    }
    return answer;
}

// Lists the shared material instances and textures no building uses, and with --yes deletes them (issue 220). The
// answer is the link report: "shared_clean" is "dry_run" or "done" and each shared asset is in "assets".
Answer linkClean(const EngineLink& link, const RunContext& context, const LinkArgs& args) {
    const std::string id(link.id());
    const std::string command = "link " + id + " clean";
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    EngineLinkRequest request;
    request.projectFolder = folder;
    request.project = document.project();
    request.link = id;
    request.editor = args.editor;
    request.action = EngineAction::CleanShared;
    request.cleanDelete = args.yes;
    if (!args.only.empty()) {
        // The paths a dry run listed and the user confirmed. They only make sense together with --yes.
        if (!args.yes) {
            return badArguments(command, "bad_arguments", "--only goes with --yes: it limits the delete to the listed assets.");
        }
        std::string rest = args.only;
        for (std::size_t at = 0; at <= rest.size();) {
            const std::size_t comma = rest.find(',', at);
            const std::string path = rest.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
            if (!path.empty()) {
                request.cleanOnly.push_back(path);
            }
            if (comma == std::string::npos) {
                break;
            }
            at = comma + 1;
        }
        if (request.cleanOnly.empty()) {
            return badArguments(command, "bad_arguments", "--only needs at least one asset path.");
        }
    }
    const SessionKeeper keeper(folder);
    const EngineLinkReport report =
        runEngineLink(request, linkProgress(args.quiet ? nullptr : context.progress, ""), stopToken(context));
    if (!report.status.ok()) {
        return failure(command, report.status);
    }
    return success(command, engineLinkReportToJson(report));
}

// Answers with the last report of the link, read from build/links/<id>/link_report.json.
Answer linkReport(const EngineLink& link, const RunContext& context, const LinkArgs& args) {
    const std::string id(link.id());
    const std::string command = "link " + id + " report";
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    const EngineLinkReportRead read = readEngineLinkReport(folder, id);
    if (!read.status.ok()) {
        return failure(command, read.status);
    }
    return success(command, engineLinkReportToJson(read.report));
}

// The plugin's state in an Unreal project as the answer gives it.
Json pluginStateJson(const UnrealPluginCheck& check) {
    const UnrealPluginState& state = check.state;
    Json out = Json::object();
    out["uproject"] = pathToUtf8(state.uproject);
    out["engine_version"] = state.engineVersion.empty() ? Json(nullptr) : Json(state.engineVersion);
    out["state"] = std::string(unrealPluginStateName(state));
    out["installed_version"] = state.installedVersion.empty() ? Json(nullptr) : Json(state.installedVersion);
    out["shipped_version"] = state.shippedVersion;
    out["build"] = state.prebuilt ? "prebuilt" : "source";
    out["plugin_enabled"] = state.enabled;
    out["python_enabled"] = state.python;
    out["editor_open"] = check.editor.has_value();
    out["loaded"] = check.loaded ? Json(*check.loaded) : Json(nullptr);
    return out;
}

// Shows the state of the Plynth Link plugin in the open Unreal project, or with "install" puts it in: copies the
// plugin and switches it and Unreal's Python plugin on in the project file.
Answer linkPlugin(const EngineLink& link, const RunContext& context, const LinkArgs& args) {
    const bool installing = args.pluginAction == "install";
    const std::string command = "link " + std::string(link.id()) + " plugin" + (installing ? " install" : "");
    const UnrealDiscovery open = findUnrealEditors(kSendEditorWait, stopToken(context));
    if (open.status.code == ErrorCode::Cancelled) {
        return failure(command, open.status);
    }
    std::filesystem::path linked;
    const ExportOptionsRead read = readExportOptions(resolveProjectFolder(context, args.project));
    if (read.status.ok()) {
        const EngineLinkOptions options = engineLinkOptions(read.options, kUnrealLinkId);
        if (options.target) {
            linked = options.target->projectRoot;
        }
    }
    const std::filesystem::path named = args.uproject.empty() ? std::filesystem::path()
                                                              : std::filesystem::absolute(pathFromUtf8(args.uproject));
    const UnrealProjectChoice choice = chooseUnrealProject(named, linked, open.editors);
    if (!choice.status.ok()) {
        return failure(command, choice.status);
    }
    UnrealPluginCheck check = checkUnrealPlugin(choice.folder, open.editors);
    if (!check.state.status.ok()) {
        return failure(command, check.state.status);
    }
    Json result = pluginStateJson(check);
    // Only a plugin that is in the project and switched on waits for a restart; a missing one needs install first.
    bool restart = check.editor.has_value() && check.loaded == std::optional<bool>(false) &&
                   unrealPluginStateName(check.state) == "installed";
    if (installing) {
        const UnrealPluginResult installed = installUnrealPlugin(choice.folder, check.state.engineVersion);
        if (!installed.status.ok()) {
            return failure(command, installed.status);
        }
        check.state = unrealPluginState(choice.folder, check.state.engineVersion);
        result = pluginStateJson(check);
        Json changed = Json::object();
        changed["copied"] = installed.copied;
        changed["enabled_plugins"] = installed.enabledPlugins;
        result["changed"] = std::move(changed);
        restart = check.editor.has_value() && (installed.installed || restart);
    }
    result["restart_needed"] = restart;
    Answer answer = success(command, std::move(result));
    if (restart) {
        answer.warnings.push_back({"restart_needed", "Unreal has this project open. Restart Unreal once so it loads Plynth Link."});
    }
    return answer;
}

using LinkHandler = Answer (*)(const EngineLink&, const RunContext&, const LinkArgs&);

// Makes one command of a link. addOptions adds the options the command takes besides --project.
CommandSpec linkSpec(const EngineLink* link, const std::string& verb, std::string description, LinkHandler handler,
                     std::function<void(CLI::App&, LinkArgs&)> addOptions = {}) {
    CommandSpec spec;
    spec.words = {"link", std::string(link->id()), verb};
    spec.description = std::move(description);
    spec.setup = [link, handler, addOptions](CLI::App& sub) -> Handler {
        auto args = std::make_shared<LinkArgs>();
        addProjectOption(sub, args->project);
        if (addOptions) {
            addOptions(sub, *args);
        }
        return [link, handler, args](const RunContext& context) { return handler(*link, context, *args); };
    };
    return spec;
}

// Adds the options of send.
void addSendOptions(CLI::App& sub, LinkArgs& args) {
    addEngineOption(sub, args.engine);
    addLibraryOption(sub, args.library);
    sub.add_option("--editor", args.editor,
                   "The editor to send to, by the id 'link status' lists. Default: the linked project's editor, or "
                   "the only one open.")
        ->type_name("id");
    sub.add_flag("--force", args.force, "Send even when a check of the link's export failed.");
    sub.add_flag("--no-reuse", args.noReuse, "Export the building again, even when nothing changed since the last send.");
    sub.add_option("--shell-only", args.shellOnly,
                   "For this send only. on: nothing but the outside of the building, with pictures of its rooms in the windows. "
                   "off: the whole building. Default: the choice saved with 'set --shell-only'. A sync after a build uses the "
                   "saved choice.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_flag("--self-check", args.selfCheck, "Let the editor check the import afterwards. For tests.");
    sub.add_option("--screenshot", args.screenshot, "With --self-check: save a picture of the level to this file.")
        ->type_name("file");
    sub.add_option("--swap-probe", args.swapProbe,
                   "With --self-check: put the engine's own material on this slot first and check that the import "
                   "keeps it. For tests.")
        ->type_name("slot");
    sub.add_option("--what", args.what,
                   "What to send this time: a list of shell (walls, floors, slabs, ceilings and roofs), openings "
                   "(doors and windows) and props (furniture and everything else). Default: the list stored with "
                   "'set --send', else all three.")
        ->type_name("shell,openings,props");
    sub.add_option("--part", args.part,
                   "The older form of --what, kept for one more release: shell, parts (openings and props) or all.")
        ->type_name("shell|parts|all");
    sub.add_flag("--quiet", args.quiet, "Write no progress lines to standard error.");
}

// Adds the options of sync.
void addSyncOptions(CLI::App& sub, LinkArgs& args) {
    addLibraryOption(sub, args.library);
    sub.add_option("--editor", args.editor,
                   "The editor to sync to, by the id 'link status' lists. Default: the linked project's editor.")
        ->type_name("id");
    sub.add_flag("--force", args.force, "Sync even when a check of the link's export failed.");
    sub.add_flag("--no-reuse", args.noReuse, "Export and send everything again, even what did not change.");
    sub.add_flag("--quiet", args.quiet, "Write no progress lines to standard error.");
}

// Adds the options of live.
void addLiveOptions(CLI::App& sub, LinkArgs& args) {
    addLibraryOption(sub, args.library);
}

// Adds the options of remove.
void addRemoveOptions(CLI::App& sub, LinkArgs& args) {
    sub.add_option("--editor", args.editor,
                   "The editor to remove the building from, by the id 'link status' lists. Default: the linked "
                   "project's editor, or the only one open.")
        ->type_name("id");
    sub.add_flag("--with-folder", args.withFolder,
                 "Also delete the building's content folder (its Blueprint, meshes, materials and textures) and the "
                 "shared kit pieces no other building uses. Library assets and anything another level uses are kept. "
                 "Needs --yes.");
    sub.add_flag("--yes", args.yes, "Confirm --with-folder.");
    sub.add_flag("--self-check", args.selfCheck, "With --screenshot, save a picture of the level afterwards. For tests.");
    sub.add_option("--screenshot", args.screenshot, "With --self-check: save a picture of the level to this file.")
        ->type_name("file");
    sub.add_flag("--quiet", args.quiet, "Write no progress lines to standard error.");
}

// Adds the options of clean.
void addCleanOptions(CLI::App& sub, LinkArgs& args) {
    sub.add_option("--editor", args.editor,
                   "The editor to clean, by the id 'link status' lists. Default: the linked project's editor, or the "
                   "only one open.")
        ->type_name("id");
    sub.add_flag("--yes", args.yes,
                 "Delete the shared material instances and textures nothing uses. Without it the command only lists "
                 "what would go.");
    sub.add_option("--only", args.only,
                   "With --yes: delete only these shared assets, the package paths a dry run listed, separated by "
                   "commas. One that something uses by now is kept. Default: everything unused.")
        ->type_name("paths");
    sub.add_flag("--quiet", args.quiet, "Write no progress lines to standard error.");
}

// Adds the options of set.
void addSetOptions(CLI::App& sub, LinkArgs& args) {
    sub.add_option("--pack-materials", args.packMaterials,
                   "on: the materials and textures go over as ready material assets. off: meshes only.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--grouped", args.grouped,
                   "Not used by Unreal Engine, whose Blueprint holds the groups as parts. Kept for links that group.")
        ->check(CLI::IsMember({"on", "off", "auto"}));
    sub.add_option("--kit", args.kit,
                   "on: send the building as a modular kit too. off: the building only. On unless the project turned "
                   "it off.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--gameplay", args.gameplay, "Send the gameplay data file.")->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--starter-level", args.starterLevel,
                   "on: also make a starter level with sky, sun, fog and exposure, once. A level that is already there "
                   "is never changed.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--atlas", args.atlas, "Put the pictures of small fittings and props on shared atlas pages in every send "
                   "and every export. No picture is made smaller. Saved as a shared export choice of the project, the same "
                   "as 'export options set --atlas'.")->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--trim-sheets", args.trimSheets, "Put the pictures of trims on shared trim sheets in every send and "
                   "every export. No picture is made smaller. Saved as a shared export choice of the project.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--bake-wear", args.bakeWear, "Write the vertex colour layer Plynth_Shape in every send and every "
                   "export. Saved as a shared export choice of the project.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--tint", args.tint,
                   "The colour every placed copy is multiplied by, red,green,blue from 0 to 4; 1,1,1 changes nothing. "
                   "With --copy, for that placed copy only.")
        ->type_name("R,G,B");
    sub.add_option("--wear", args.wear, "Worn edges, from 0 (none) to 1. With --copy, for that placed copy only.")
        ->type_name("0..1");
    sub.add_option("--dirt", args.dirt, "Dirt in corners, from 0 (none) to 1. With --copy, for that placed copy only.")
        ->type_name("0..1");
    sub.add_option("--random", args.random,
                   "How much each placed copy varies by where it stands, from 0 (not at all) to 1, so copies placed "
                   "by PCG differ. With --copy, for that placed copy only.")
        ->type_name("0..1");
    sub.add_option("--copy", args.copy,
                   "The label of a placed copy in the open Unreal level that --tint, --wear, --dirt and --random change "
                   "instead of the whole Blueprint.")
        ->type_name("LABEL");
    sub.add_option("--copy-clear", args.copyClear, "Forget the own variation of a placed copy; it shows the Blueprint's again.")
        ->type_name("LABEL");
    sub.add_option("--far-glass", args.farGlass,
                   "From this many metres on, windows show a cheap opaque glass instead of see-through glass. on is "
                   "60 m (the default), off keeps see-through glass at every distance.")
        ->type_name("METRES|on|off");
    sub.add_option("--fake-interiors", args.fakeInteriors,
                   "on: the windows show pictures of rooms instead of glass, for a building nobody enters.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--interiors-folder", args.interiorsFolder,
                   "A folder of PNG or JPEG room pictures for the fake interiors, or rooms for pictures of the "
                   "building's own rooms (the default).")
        ->type_name("FOLDER|rooms");
    sub.add_option("--nanite", args.nanite,
                   "on (the default): every opaque or masked mesh uses Nanite, with all its triangles and a full detail "
                   "fallback. off: no mesh gets Nanite.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--lods", args.lods,
                   "on (the default): meshes without Nanite, such as glass, get distance versions Unreal Engine makes "
                   "at half and a quarter of their triangles; the mesh itself is never changed. off: none.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--cheap-small-props", args.cheapSmallProps,
                   "on (the default): props up to 0.5 m stay out of Lumen's distance fields and props up to 0.15 m "
                   "have no collision. off: every prop keeps both.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--merge-parts", args.mergeParts,
                   "on (the default): the small parts that never move are joined into one mesh for each floor and the "
                   "placed kit pieces into the shell, so many buildings cost less. off: every part and kit piece keeps "
                   "a component of its own, for games that look them up one by one.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--light-distance", args.lightDistance,
                   "The distance in metres at which each light of the building fades out, twice that for lights "
                   "outside the rooms. Default 40. off: lights never fade out.")
        ->type_name("METRES|off");
    sub.add_option("--openings", args.openings,
                   "near (the default): doors and windows are still meshes of the building and become real door and "
                   "window actors only near the player. always: every one is a real actor everywhere.")
        ->check(CLI::IsMember({"near", "always"}));
    sub.add_option("--openings-radius", args.openingsRadius,
                   "The distance in metres from the player within which doors and windows are real actors. Default 30.")
        ->type_name("METRES");
    sub.add_option("--packed-level", args.packedLevel,
                   "on: also send the building as a packed level, a level of its still meshes (LV_<Building>_Packed) and "
                   "the Packed Level Actor Blueprint made from it (BPP_<Building>), for static buildings nobody enters. "
                   "It has no lights, real doors or windows or interior. Default off.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--interior-floors", args.interiorFloors,
                   "on: the inside of a building with 4 floors or more is sent apart, with one Blueprint for each floor "
                   "(BP_<Building>_Interior_<floor>), so a game can load and draw the rooms floor by floor while the "
                   "outside always shows. Stairs stay with the building. Default off.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--light-scale", args.lightScale,
                   "How bright the building's lights are in Unreal Engine. auto (the default): they follow the level's "
                   "sun, or its moon at night. A number above 0 and up to 100 multiplies the real lumens of every "
                   "light instead, for example 0.005 for a level with a sun of 10 lux.")
        ->type_name("auto|NUMBER");
    sub.add_option("--shadows-per-room", args.shadowsPerRoom,
                   "How many real lights in one room cast shadows in Unreal Engine, 0 to 16: the room's main light first, "
                   "then its strongest. Outside the rooms only main lights do. Default 1. A project light budget that is "
                   "on decides instead.")
        ->type_name("N");
    sub.add_option("--light-shadows", args.lightShadows,
                   "room (the default): the shadows per room rule. all: every real light casts shadows with no limit, "
                   "as before 0.6.1.")
        ->check(CLI::IsMember({"room", "all"}));
    sub.add_option("--auto-sync", args.autoSync, "Sync the linked editor after every good build.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--live-sync", args.liveSync,
                   "Show furniture, light, paint, wall, door and window changes made in the app in the linked editor, without a "
                   "build.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--sync", args.sync, "The older form of --auto-sync, kept for one more release.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--send", args.sendSet,
                   "What a send, a sync and the sync after a build deliver: a list of shell, openings (doors and "
                   "windows) and props (furniture and everything else). Default: all three.")
        ->type_name("shell,openings,props");
    sub.add_option("--split-interior", args.splitInterior,
                   "on: the rooms of the building are separate meshes (SM_<Building>_<floor>_Inside) so the engine can "
                   "hide them while the player is outside. Off by default. Saved as a shared export choice of the project.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--exterior-version", args.exteriorVersion,
                   "on: also make BP_<Building>_Exterior, the outside only version of the building for buildings the "
                   "player never enters. Off by default. Saved as a shared export choice of the project.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--shell-only", args.shellOnly,
                   "on: every send and every export makes nothing but the outside of the building, with pictures of its rooms in "
                   "the windows, for buildings the player never enters. Off by default. Saved as a shared export choice of the "
                   "project.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--door-class", args.doorClass,
                   "Your own door Blueprint, placed in place of Plynth's door class with the same mesh, place and "
                   "values, for example /Game/Gameplay/BP_MyDoor. none: Plynth's own.")
        ->type_name("PATH|none");
    sub.add_option("--window-class", args.windowClass, "Your own window Blueprint, as --door-class. none: Plynth's own.")
        ->type_name("PATH|none");
    sub.add_option("--light-class", args.lightClass,
                   "Your own light Blueprint, placed in place of each light with its brightness, colour, reach and "
                   "room. none: Plynth's lights and light switch.")
        ->type_name("PATH|none");
    sub.add_option("--spatially-loaded", args.spatiallyLoaded,
                   "World Partition: on, copies stream in and out with the grid. off: always loaded.")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--hlod-layer", args.hlodLayer,
                   "World Partition: the HLOD layer that merges far copies, made when missing, for example "
                   "/Game/Plynth/HLOD_Plynth_Buildings. none: no layer.")
        ->type_name("PATH|none");
    sub.add_option("--building-type", args.buildingType,
                   "The kind of building, sent as the actor tag Type.<type> for PCG and game code, for example House. "
                   "none: no type tag.")
        ->type_name("TEXT|none");
}

}

bool linkLibrary(const std::string& command, const RunContext& context, const std::string& libraryOption,
                 std::optional<LibraryPaths>& library, Answer& failed) {
    if (!libraryOption.empty()) {
        OpenedMaterialCatalog opened;
        if (!openMaterialCatalog(command, context, libraryOption, opened, failed)) {
            return false;
        }
        library = opened.paths;
        registerShapesOf(*library);
        return true;
    }
    const SettingsLoad loaded = loadSettings();
    if (!loaded.status.ok()) {
        failed = failure(command, loaded.status);
        return false;
    }
    if (loaded.settings.library) {
        library = libraryPaths(*loaded.settings.library);
        registerShapesOf(*library);
    }
    return true;
}

void addLinkSync(Answer& answer, const EngineLinkRequest& base, std::ostream* progress, std::stop_token stop) {
    const std::vector<EngineLinkReport> reports = syncEngineLinks(base, linkProgress(progress, "link_"), stop);
    if (reports.empty()) {
        return;
    }
    Json links = Json::array();
    for (const EngineLinkReport& report : reports) {
        const EngineLink* link = findEngineLink(report.link);
        const std::string name = link != nullptr ? std::string(link->name()) : report.link;
        if (report.skipped) {
            answer.warnings.push_back({"link_skipped", report.skippedReason});
        } else if (!report.status.ok()) {
            answer.warnings.push_back({"link_failed", name + " was not updated: " + report.status.message});
        }
        links.push_back(engineLinkReportToJson(report));
    }
    answer.result["links"] = std::move(links);
}

std::vector<CommandSpec> linkCommands() {
    std::vector<CommandSpec> specs;
    CommandSpec list;
    list.words = {"link", "list"};
    list.description = "List the game engine links, with this project's settings for each when the folder holds a project.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto args = std::make_shared<LinkArgs>();
        addProjectOption(sub, args->project);
        return [args](const RunContext& context) { return linkList(context, *args); };
    };
    specs.push_back(std::move(list));

    for (const EngineLink* link : allEngineLinks()) {
        const std::string name(link->name());
        specs.push_back(linkSpec(link, "status",
                                 "Show the " + name + " editors that are open, the link's settings and the last report.",
                                 &linkStatus));
        specs.push_back(linkSpec(link, "send",
                                 "Send the last build to the project open in " + name +
                                     ". The first send links the building to that project.",
                                 &linkSend, &addSendOptions));
        specs.push_back(linkSpec(link, "sync",
                                 "Update the project linked to " + name + ": exports, then imports only what changed. "
                                 "It sends the parts stored with 'set --send'. Needs a send first.",
                                 &linkSync, &addSyncOptions));
        specs.push_back(linkSpec(link, "live",
                                 "Show moved, turned, removed and repeated items, moved lights, changed walls, doors and "
                                 "windows, and new paint on walls, floors and ceilings in " + name +
                                     " at once, with no build. Everything else waits for a build and a sync. Needs a "
                                     "send first.",
                                 &linkLive, &addLiveOptions));
        specs.push_back(linkSpec(link, "set",
                                 "Change the " + name + " link's settings: --pack-materials, --kit, --gameplay, "
                                 "--starter-level, --auto-sync, --live-sync, --send, --atlas, --trim-sheets, --bake-wear, --split-interior, --exterior-version, --shell-only, "
                                 "the door, window and light classes, World Partition, the building type, the "
                                 "variation (--tint, --wear, --dirt, --random, --copy, --copy-clear), --far-glass, "
                                 "--fake-interiors, --interiors-folder, --packed-level and --interior-floors.",
                                 &linkSet, &addSetOptions));
        specs.push_back(linkSpec(link, "unlink",
                                 "Forget the " + name + " project this building is linked to, so builds no longer "
                                 "update it. What is already in the editor stays.",
                                 &linkUnlink));
        specs.push_back(linkSpec(link, "remove",
                                 "Take the building out of the level open in " + name + " and unlink it. With "
                                 "--with-folder --yes also delete its content folder there.",
                                 &linkRemove, &addRemoveOptions));
        specs.push_back(linkSpec(link, "clean",
                                 "List the shared material instances and textures in " + name + " that no building or "
                                 "other asset uses (a dry run); with --yes delete them. Buildings share these, and "
                                 "sends and removes never delete them.",
                                 &linkClean, &addCleanOptions));
        specs.push_back(linkSpec(link, "report", "Show the last report of the " + name + " link.", &linkReport));
        if (link->id() == kUnrealLinkId) {
            specs.push_back(linkSpec(link, "plugin",
                                     "Show whether the open Unreal project has the Plynth Link plugin, or with 'install' "
                                     "put it in: it copies the plugin and switches it and Unreal's Python plugin on in the "
                                     "project. Restart Unreal once after an install.",
                                     &linkPlugin, [](CLI::App& sub, LinkArgs& args) {
                                         sub.add_option("action", args.pluginAction, "install: put the plugin into the project.")
                                             ->check(CLI::IsMember({"install"}));
                                         sub.add_option("--uproject", args.uproject,
                                                        "The Unreal project: its folder or its .uproject file. Default: the "
                                                        "project open in Unreal (the linked one when several are open), "
                                                        "else the linked project.")
                                             ->type_name("path");
                                     }));
        }
    }
    return specs;
}

}

#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/StairCores.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/commands/StairCoreCommands.h>

#include <cmath>
#include <exception>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

struct EditOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string fromFloor;
    std::string toFloor;
    std::vector<std::string> points;
    std::string rect; // x,y,width,depth
    std::string door; // north, east, south or west
    std::optional<int> doorEdge;
    std::optional<double> doorWidth;
    std::optional<double> doorHeight;
    std::optional<double> thickness;
    std::string material; // an id, or none
    std::string kind;     // stair or lift
    std::optional<double> pit;
    std::optional<double> overrun;
    std::string car;           // yes or no
    std::string liftDoorAsset; // an asset id, or none
    std::string carAsset;      // an asset id, or none

    // Whether any lift option was given.
    bool liftGiven() const {
        return pit || overrun || !car.empty() || !liftDoorAsset.empty() || !carAsset.empty();
    }
};

// The lift assets an edit reads from the library before the project is opened for writing.
struct LiftAssets {
    std::optional<PartAsset> liftDoor;
    std::optional<PartAsset> car;
};

struct RemoveOptions {
    std::string project;
    std::string id;
};

struct ListOptions {
    std::string project;
};

// Rounds to a tenth of a millimetre so answers do not carry floating point noise.
double rounded(double value) {
    return std::round(value * 1e4) / 1e4;
}

// Reads a list of numbers split by commas. False for anything else.
bool parseNumbers(const std::string& text, std::vector<double>& numbers) {
    numbers.clear();
    std::istringstream words(text);
    std::string word;
    try {
        while (std::getline(words, word, ',')) {
            std::size_t used = 0;
            numbers.push_back(std::stod(word, &used));
            if (used != word.size() || !std::isfinite(numbers.back())) {
                return false;
            }
        }
    } catch (const std::exception&) {
        return false;
    }
    return true;
}

// Reads the --points values into an outline. Each value is one point, or several split by spaces.
bool parseOutline(const std::vector<std::string>& values, std::vector<PlanXY>& outline) {
    outline.clear();
    for (const std::string& value : values) {
        std::istringstream words(value);
        std::string word;
        while (words >> word) {
            std::vector<double> pair;
            if (!parseNumbers(word, pair) || pair.size() != 2) {
                return false;
            }
            outline.push_back({pair[0], pair[1]});
        }
    }
    return true;
}

// The outline the options give, or none. False, with failed filled, for values that cannot be read.
bool readOutline(const std::string& command, const EditOptions& options, std::optional<std::vector<PlanXY>>& outline,
                 Answer& failed) {
    if (!options.points.empty() && !options.rect.empty()) {
        failed = badArguments(command, "bad_arguments", "Give --rect or --points, not both.");
        return false;
    }
    if (!options.rect.empty()) {
        std::vector<double> n;
        if (!parseNumbers(options.rect, n) || n.size() != 4) {
            failed = badArguments(command, "bad_arguments", "--rect is four numbers in metres: x,y,width,depth.");
            return false;
        }
        outline = rectangleOutline(n[0], n[1], n[2], n[3]);
    } else if (!options.points.empty()) {
        std::vector<PlanXY> points;
        if (!parseOutline(options.points, points)) {
            failed = badArguments(command, "bad_arguments", "Each point of --points must be two numbers in metres, as x,y.");
            return false;
        }
        outline = std::move(points);
    }
    return true;
}

// The core entry: its values, the clear area of the shaft and the problems the build reports for it.
Json coreEntry(const Plan& plan, const StairCore& core, const std::vector<BuildProblem>& problems) {
    Json entry = Json::object();
    entry["id"] = core.id;
    entry["from_floor"] = core.fromFloor;
    entry["to_floor"] = core.toFloor;
    Json outline = Json::array();
    for (const PlanXY& point : core.outline) {
        Json pair = Json::object();
        pair["x"] = point.x;
        pair["y"] = point.y;
        outline.push_back(std::move(pair));
    }
    entry["outline"] = std::move(outline);
    entry["thickness"] = core.thickness;
    entry["material"] = core.material ? Json(*core.material) : Json(nullptr);
    entry["door_edge"] = core.doorEdge;
    entry["door_width"] = core.doorWidth;
    entry["door_height"] = core.doorHeight;
    if (core.kind == CoreKind::Lift) {
        entry["kind"] = std::string(coreKindName(core.kind));
        entry["pit_depth"] = core.pitDepth;
        entry["overrun"] = core.overrun;
        entry["car"] = core.car;
        entry["lift_door_asset"] = core.liftDoorAsset ? Json(core.liftDoorAsset->id) : Json(nullptr);
        entry["car_asset"] = core.carAsset ? Json(core.carAsset->id) : Json(nullptr);
    }
    const std::optional<std::pair<std::size_t, std::size_t>> range = stairCoreRange(plan, core);
    entry["floors"] = range ? static_cast<int>(range->second - range->first + 1) : 0;
    const std::vector<Vec2> shaft = stairCoreShaft(core);
    entry["shaft_area"] = rounded(shaft.size() >= 3 ? std::fabs(signedArea(shaft)) : 0.0);
    Json list = Json::array();
    for (const BuildProblem& problem : problems) {
        if (problem.object != core.id && problem.object.rfind(core.id + "_", 0) != 0) {
            continue;
        }
        Json item = Json::object();
        item["code"] = problem.code;
        item["severity"] = problem.severity == BuildSeverity::Error ? "error" : "warning";
        item["message"] = problem.message;
        list.push_back(std::move(item));
    }
    entry["problems"] = std::move(list);
    return entry;
}

// The core entry for an id, read from the changed project. The build problems are worked out without the library.
Json entryFor(const Project& project, const Id& id) {
    const StairCore* core = findStairCore(project.plan, id);
    if (core == nullptr) {
        return Json::object();
    }
    return coreEntry(project.plan, *core, makeBuildPlan(project, {}).problems);
}

// Checks one material id against the library. Nothing to check for none or empty.
bool checkMaterial(const std::string& command, const RunContext& context, const EditOptions& options, Answer& failed) {
    if (options.material.empty() || options.material == "none") {
        return true;
    }
    if (!checkIdArgument(command, options.material, failed)) {
        return false;
    }
    OpenedMaterialCatalog opened;
    if (!openMaterialCatalog(command, context, options.library, opened, failed)) {
        return false;
    }
    const MaterialForUse usable = materialForUse(*opened.catalog, options.material);
    if (!usable.status.ok()) {
        failed = failure(command, usable.status);
        return false;
    }
    return true;
}

// Reads a lift asset option: none clears it, an id must be in the library, not broken and measured.
bool readLiftAsset(const std::string& command, const RunContext& context, const std::string& library, const std::string& assetId,
                   std::optional<PartAsset>& chosen, Answer& failed) {
    chosen.reset();
    if (assetId.empty() || assetId == "none") {
        return true;
    }
    if (!checkIdArgument(command, assetId, failed)) {
        return false;
    }
    OpenedCatalog opened;
    if (!openCatalog(command, context, library, opened, failed)) {
        return false;
    }
    const std::optional<AssetRecord> record = opened.catalog->asset(assetId);
    if (!record) {
        failed = failure(command, fail(ErrorCode::NotFound, "There is no asset " + assetId + " in the library."));
        return false;
    }
    if (record->state == AssetState::Broken) {
        failed = failure(command, fail(ErrorCode::InvalidValue, "The asset " + assetId + " is broken: " + record->problem));
        return false;
    }
    const AssetInfoRead read = readAssetInfo(record->folder / "info.json", record->id);
    if (!read.status.ok()) {
        failed = failure(command, read.status);
        return false;
    }
    chosen = partAssetFor(read.info);
    if (!chosen) {
        failed = failure(command, fail(ErrorCode::InvalidValue,
                                       "The asset " + assetId + " has no measured size yet. Rescan the library first."));
        return false;
    }
    return true;
}

// Reads both lift asset options.
bool readLiftAssets(const std::string& command, const RunContext& context, const EditOptions& options, LiftAssets& assets,
                    Answer& failed) {
    return readLiftAsset(command, context, options.library, options.liftDoorAsset, assets.liftDoor, failed) &&
           readLiftAsset(command, context, options.library, options.carAsset, assets.car, failed);
}

// Puts a lift asset option into a field: given empty leaves the field, none clears it, the same id keeps its look.
void applyLiftAsset(const std::string& option, const std::optional<PartAsset>& chosen, std::optional<PartAsset>& field) {
    if (option.empty()) {
        return;
    }
    if (chosen && field && field->id == chosen->id) {
        return;
    }
    field = chosen;
}

// Puts the lift options that were given into a core. False, with failed filled, for values that cannot be read or
// lift options on a core that is not a lift.
bool applyLiftOptions(const std::string& command, const EditOptions& options, const LiftAssets& assets, StairCore& core,
                      Answer& failed) {
    if (!options.kind.empty()) {
        const std::optional<CoreKind> kind = coreKindFromName(options.kind);
        if (!kind) {
            failed = badArguments(command, "bad_arguments", "--kind is stair or lift.");
            return false;
        }
        core.kind = *kind;
    }
    if (options.liftGiven() && core.kind != CoreKind::Lift) {
        failed = badArguments(command, "bad_arguments", "The lift options need a lift: add --kind lift.");
        return false;
    }
    if (options.pit) {
        core.pitDepth = *options.pit;
    }
    if (options.overrun) {
        core.overrun = *options.overrun;
    }
    if (!options.car.empty()) {
        if (options.car != "yes" && options.car != "no") {
            failed = badArguments(command, "bad_arguments", "--car is yes or no.");
            return false;
        }
        core.car = options.car == "yes";
    }
    applyLiftAsset(options.liftDoorAsset, assets.liftDoor, core.liftDoorAsset);
    applyLiftAsset(options.carAsset, assets.car, core.carAsset);
    if (core.kind != CoreKind::Lift) {
        core.liftDoorAsset.reset();
        core.carAsset.reset();
    }
    return true;
}

// Puts the options that were given into a core. False, with failed filled, for a door side that is not one.
bool applyOptions(const std::string& command, const EditOptions& options, const std::optional<std::vector<PlanXY>>& outline,
                  StairCore& core, Answer& failed) {
    if (outline) {
        core.outline = *outline;
    }
    if (!options.fromFloor.empty()) {
        core.fromFloor = options.fromFloor;
    }
    if (!options.toFloor.empty()) {
        core.toFloor = options.toFloor;
    }
    if (options.thickness) {
        core.thickness = *options.thickness;
    }
    if (options.doorWidth) {
        core.doorWidth = *options.doorWidth;
    }
    if (options.doorHeight) {
        core.doorHeight = *options.doorHeight;
    }
    if (options.doorEdge && !options.door.empty()) {
        failed = badArguments(command, "bad_arguments", "Give --door or --door-edge, not both.");
        return false;
    }
    if (options.doorEdge) {
        core.doorEdge = *options.doorEdge;
    }
    if (!options.door.empty()) {
        const std::optional<int> edge = doorEdgeForSide(core.outline, options.door);
        if (!edge) {
            failed = badArguments(command, "bad_arguments", "--door is north, east, south or west.");
            return false;
        }
        core.doorEdge = *edge;
    }
    if (options.material == "none") {
        core.material.reset();
    } else if (!options.material.empty()) {
        core.material = options.material;
    }
    return true;
}

// Adds a core. It needs an outline; the floors default to the first and the last floor, the door to the south.
Answer coreAdd(const RunContext& context, const EditOptions& options) {
    const std::string command = "stair-core add";
    Answer failed;
    std::optional<std::vector<PlanXY>> outline;
    if (!readOutline(command, options, outline, failed) || !checkMaterial(command, context, options, failed)) {
        return failed;
    }
    if (!outline) {
        return badArguments(command, "bad_arguments", "Give the outline with --rect x,y,width,depth or --points.");
    }
    LiftAssets assets;
    if (!readLiftAssets(command, context, options, assets, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Plan& plan = document.plan();
        StairCore core;
        core.fromFloor = plan.floors.front().id;
        core.toFloor = plan.floors.back().id;
        EditOptions given = options;
        if (given.door.empty() && !given.doorEdge) {
            given.door = "south";
        }
        Answer refused;
        if (!applyOptions(command, given, outline, core, refused) || !applyLiftOptions(command, given, assets, core, refused)) {
            return refused;
        }
        auto added = std::make_unique<AddStairCoreCommand>(core);
        const AddStairCoreCommand* raw = added.get();
        if (!runCommand(command, document, std::move(added), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), raw->newStairCoreId()));
    });
}

// Changes the values of a core as one step. What is left out stays.
Answer coreSet(const RunContext& context, const EditOptions& options) {
    const std::string command = "stair-core set";
    if (options.fromFloor.empty() && options.toFloor.empty() && options.points.empty() && options.rect.empty() &&
        options.door.empty() && !options.doorEdge && !options.doorWidth && !options.doorHeight && !options.thickness &&
        options.material.empty() && options.kind.empty() && !options.liftGiven()) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --from-floor, --to-floor, --rect, --points, --door, --door-edge, "
                            "--door-width, --door-height, --thickness, --material, --kind and the lift options.");
    }
    Answer failed;
    std::optional<std::vector<PlanXY>> outline;
    if (!readOutline(command, options, outline, failed) || !checkMaterial(command, context, options, failed)) {
        return failed;
    }
    LiftAssets assets;
    if (!readLiftAssets(command, context, options, assets, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const StairCore* current = findStairCore(document.plan(), options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no stair core " + options.id + "."));
        }
        StairCore values = *current;
        Answer refused;
        if (!applyOptions(command, options, outline, values, refused) ||
            !applyLiftOptions(command, options, assets, values, refused) ||
            !runCommand(command, document, std::make_unique<SetStairCoreCommand>(options.id, values), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), options.id));
    });
}

// Removes a core.
Answer coreRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "stair-core remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveStairCoreCommand>(options.id); },
        [&](const Plan&, const RemoveStairCoreCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the cores of the plan.
Answer coreList(const RunContext& context, const ListOptions& options) {
    const std::string command = "stair-core list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Plan& plan = document.plan();
    const std::vector<BuildProblem> problems =
        plan.stairCores.empty() ? std::vector<BuildProblem>{} : makeBuildPlan(document.project(), {}).problems;
    Json cores = Json::array();
    for (const StairCore& core : plan.stairCores) {
        cores.push_back(coreEntry(plan, core, problems));
    }
    Json result = Json::object();
    result["stair_cores"] = std::move(cores);
    return success(command, std::move(result));
}

// Adds the value options that stair-core add and stair-core set share.
void addValueOptions(CLI::App& sub, EditOptions& options, bool adding) {
    sub.add_option("--from-floor", options.fromFloor,
                   adding ? "The lowest floor of the core. Default: the first floor." : "The lowest floor of the core.")
        ->type_name("id");
    sub.add_option("--to-floor", options.toFloor,
                   adding ? "The highest floor of the core. Default: the last floor." : "The highest floor of the core.")
        ->type_name("id");
    sub.add_option("--rect", options.rect, "A rectangle along the centre line of the walls: x,y,width,depth in metres.")
        ->type_name("x,y,w,d");
    sub.add_option("--points", options.points,
                   "A polygon along the centre line of the walls, at least three points, each as x,y in metres.")
        ->type_name("x,y ...")
        ->expected(1, -1);
    sub.add_option("--door", options.door,
                   adding ? "The side that has the door on every floor. Default: south."
                          : "The side that has the door on every floor.")
        ->type_name("north|east|south|west");
    sub.add_option("--door-edge", options.doorEdge, "The outline edge, counted from 0, that has the door. Instead of --door.")
        ->type_name("n");
    sub.add_option("--door-width", options.doorWidth, "Width of the door, 0.5 to 3 metres. Default: 0.9.")->type_name("metres");
    sub.add_option("--door-height", options.doorHeight, "Height of the door, 1.5 to 4 metres. Default: 2.1.")->type_name("metres");
    sub.add_option("--thickness", options.thickness, "Wall thickness, 0.05 to 1 metre. Default: 0.2.")->type_name("metres");
    sub.add_option("--material", options.material, "Material id for the wall faces, or none for the project's wall default.")
        ->type_name("id");
    sub.add_option("--kind", options.kind,
                   adding ? "stair for walls round a stair, or lift for a lift shaft with a pit, an overrun, a car and a "
                            "lift door on each floor. Default: stair."
                          : "stair for walls round a stair, or lift for a lift shaft.")
        ->type_name("stair|lift");
    sub.add_option("--pit", options.pit, "Lifts: depth of the pit below the lowest floor, 0 to 3 metres. Default: 1.2.")
        ->type_name("metres");
    sub.add_option("--overrun", options.overrun,
                   "Lifts: height of the shaft above the highest floor's ceiling, through its roof, 0 to 6 metres. Default: 1.")
        ->type_name("metres");
    sub.add_option("--car", options.car, "Lifts: a lift car at the lowest floor. Default: yes.")->type_name("yes|no");
    sub.add_option("--lift-door-asset", options.liftDoorAsset,
                   "Lifts: a library asset that replaces Plynth's lift door on every floor, or none for Plynth's door.")
        ->type_name("id|none");
    sub.add_option("--car-asset", options.carAsset, "Lifts: a library asset that replaces Plynth's lift car, or none for Plynth's car.")
        ->type_name("id|none");
}

}

std::vector<CommandSpec> stairCoreCommands() {
    CommandSpec add;
    add.words = {"stair-core", "add"};
    add.description = "Add a stair core: walls round a stair through a range of floors, with a door on each floor and "
                      "one shaft cut through every slab in the range. The stairs inside are ordinary stairs. With --kind "
                      "lift it is a lift shaft with a pit, an overrun through the roof, a car and a lift door on each floor.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        addValueOptions(sub, *options, true);
        return [options](const RunContext& context) { return coreAdd(context, *options); };
    };

    CommandSpec set;
    set.words = {"stair-core", "set"};
    set.description = "Change the floors, outline, door, thickness, material or kind of a stair core, and the pit, overrun, "
                      "car and assets of a lift.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the stair core.")->type_name("id")->required();
        addValueOptions(sub, *options, false);
        return [options](const RunContext& context) { return coreSet(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"stair-core", "remove"};
    remove.description = "Remove a stair core. The stairs inside it stay.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the stair core.")->type_name("id")->required();
        return [options](const RunContext& context) { return coreRemove(context, *options); };
    };

    CommandSpec list;
    list.words = {"stair-core", "list"};
    list.description = "List the stair cores with their values, shaft area and the problems the build would report.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        return [options](const RunContext& context) { return coreList(context, *options); };
    };

    return {add, set, remove, list};
}

}

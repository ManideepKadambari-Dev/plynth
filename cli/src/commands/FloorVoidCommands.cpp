#include "../CatalogCommon.h"
#include "../Common.h"
#include "../PartAssetCommon.h"

#include <plynth/core/FloorVoids.h>
#include <plynth/core/catalog/MaterialCatalog.h>
#include <plynth/core/commands/FloorVoidCommands.h>
#include <plynth/core/commands/RemoveObjectCommands.h>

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
    std::string floor;
    std::vector<std::string> points;
    std::string rect;            // x,y,width,depth
    std::string toFloor;         // a floor id, or none
    std::string railing;         // on or off
    std::string railingStyle;
    std::optional<double> railingHeight;
    std::string railingMaterial; // an id, or none
    std::string glassMaterial;   // an id, or none
    std::string postAsset;       // a catalog asset id, or none
    std::string panelAsset;      // a catalog asset id, or none
};

struct RemoveOptions {
    std::string project;
    std::string id;
};

struct ListOptions {
    std::string project;
    std::string floor;
};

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

// Reads the --outline values into an outline. Each value is one point, or several split by spaces.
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
        failed = badArguments(command, "bad_arguments", "Give --rect or --outline, not both.");
        return false;
    }
    if (!options.rect.empty()) {
        std::vector<double> n;
        if (!parseNumbers(options.rect, n) || n.size() != 4) {
            failed = badArguments(command, "bad_arguments", "--rect is four numbers in metres: x,y,width,depth.");
            return false;
        }
        outline = std::vector<PlanXY>{{n[0], n[1]}, {n[0] + n[2], n[1]}, {n[0] + n[2], n[1] + n[3]}, {n[0], n[1] + n[3]}};
    } else if (!options.points.empty()) {
        std::vector<PlanXY> points;
        if (!parseOutline(options.points, points)) {
            failed = badArguments(command, "bad_arguments", "Each point of --outline must be two numbers in metres, as x,y.");
            return false;
        }
        outline = std::move(points);
    }
    return true;
}

// Text for an optional value: the value, or null.
Json textOrNull(const std::optional<std::string>& text) {
    return text ? Json(*text) : Json(nullptr);
}

// The void entry: its values and the problems the build reports for it.
Json voidEntry(const Project& project, const Floor& floor, const FloorVoid& floorVoid) {
    Json entry = Json::object();
    entry["id"] = floorVoid.id;
    entry["floor"] = floor.id;
    Json outline = Json::array();
    for (const PlanXY& point : floorVoid.outline) {
        Json pair = Json::array();
        pair.push_back(point.x);
        pair.push_back(point.y);
        outline.push_back(std::move(pair));
    }
    entry["outline"] = std::move(outline);
    entry["to_floor"] = textOrNull(floorVoid.toFloor);
    entry["railing"] = floorVoid.railing;
    entry["railing_style"] = floorVoid.railingStyle;
    entry["railing_height"] = floorVoid.railingHeight;
    entry["railing_material"] = textOrNull(floorVoid.railingMaterial);
    entry["glass_material"] = textOrNull(floorVoid.glassMaterial);
    entry["post_asset"] = partAssetJson(floorVoid.postAsset);
    entry["panel_asset"] = partAssetJson(floorVoid.panelAsset);
    entry["problems"] = partMakerProblems(project, floor, "void_railings", floorVoid.id);
    return entry;
}

// The void entry for an id, read from the changed project.
Json entryFor(const Project& project, const Id& id) {
    const Floor* floor = findFloorContaining(project.plan, id);
    const FloorVoid* found = floor == nullptr ? nullptr : findFloorVoid(*floor, id);
    if (found == nullptr) {
        return Json::object();
    }
    return voidEntry(project, *floor, *found);
}

// Checks the material ids of the options against the library. Nothing to check for none or empty.
bool checkMaterials(const std::string& command, const RunContext& context, const EditOptions& options, Answer& failed) {
    std::vector<std::string> ids;
    for (const std::string* id : {&options.railingMaterial, &options.glassMaterial}) {
        if (!id->empty() && *id != "none") {
            ids.push_back(*id);
        }
    }
    if (ids.empty()) {
        return true;
    }
    for (const std::string& id : ids) {
        if (!checkIdArgument(command, id, failed)) {
            return false;
        }
    }
    OpenedMaterialCatalog opened;
    if (!openMaterialCatalog(command, context, options.library, opened, failed)) {
        return false;
    }
    for (const std::string& id : ids) {
        const MaterialForUse usable = materialForUse(*opened.catalog, id);
        if (!usable.status.ok()) {
            failed = failure(command, usable.status);
            return false;
        }
    }
    return true;
}

// Puts a material option on a field: none clears it, empty leaves it.
void putMaterial(const std::string& option, std::optional<std::string>& field) {
    if (option == "none") {
        field.reset();
    } else if (!option.empty()) {
        field = option;
    }
}

// Puts the options that were given into a void.
void applyOptions(const EditOptions& options, const std::optional<std::vector<PlanXY>>& outline, FloorVoid& floorVoid) {
    if (outline) {
        floorVoid.outline = *outline;
    }
    if (options.toFloor == "none") {
        floorVoid.toFloor.reset();
    } else if (!options.toFloor.empty()) {
        floorVoid.toFloor = options.toFloor;
    }
    if (!options.railing.empty()) {
        floorVoid.railing = options.railing == "on";
    }
    if (!options.railingStyle.empty()) {
        floorVoid.railingStyle = options.railingStyle;
    }
    if (options.railingHeight) {
        floorVoid.railingHeight = *options.railingHeight;
    }
    putMaterial(options.railingMaterial, floorVoid.railingMaterial);
    putMaterial(options.glassMaterial, floorVoid.glassMaterial);
}

// Reads the outline, the materials and both asset options before anything is opened for writing.
bool readInputs(const std::string& command, const RunContext& context, const EditOptions& options,
                std::optional<std::vector<PlanXY>>& outline, PartAssetChoice& postAsset, PartAssetChoice& panelAsset,
                Answer& failed) {
    return readOutline(command, options, outline, failed) && checkMaterials(command, context, options, failed) &&
           choosePartAsset(command, context, options.library, "--post-asset", options.postAsset, postAsset, failed) &&
           choosePartAsset(command, context, options.library, "--panel-asset", options.panelAsset, panelAsset, failed);
}

// Adds a void to a floor above another. It needs a floor and an outline.
Answer voidAdd(const RunContext& context, const EditOptions& options) {
    const std::string command = "void add";
    Answer failed;
    std::optional<std::vector<PlanXY>> outline;
    PartAssetChoice postAsset;
    PartAssetChoice panelAsset;
    if (!readInputs(command, context, options, outline, postAsset, panelAsset, failed)) {
        return failed;
    }
    if (!outline) {
        return badArguments(command, "bad_arguments", "Give the outline with --rect x,y,width,depth or --outline.");
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer refused;
        const Floor* floor = resolveFloor(command, document.plan(), options.floor, refused);
        if (floor == nullptr) {
            return refused;
        }
        FloorVoid floorVoid;
        applyOptions(options, outline, floorVoid);
        putPartAsset(floorVoid.postAsset, postAsset);
        putPartAsset(floorVoid.panelAsset, panelAsset);
        auto added = std::make_unique<AddFloorVoidCommand>(floor->id, floorVoid);
        const AddFloorVoidCommand* raw = added.get();
        if (!runCommand(command, document, std::move(added), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), raw->newFloorVoidId()));
    });
}

// Changes the values of a void as one step. What is left out stays.
Answer voidSet(const RunContext& context, const EditOptions& options) {
    const std::string command = "void set";
    if (options.points.empty() && options.rect.empty() && options.toFloor.empty() && options.railing.empty() &&
        options.railingStyle.empty() && !options.railingHeight && options.railingMaterial.empty() &&
        options.glassMaterial.empty() && options.postAsset.empty() && options.panelAsset.empty()) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --rect, --outline, --to-floor, --railing, --railing-style, "
                            "--railing-height, --railing-material, --glass-material, --post-asset and --panel-asset.");
    }
    Answer failed;
    std::optional<std::vector<PlanXY>> outline;
    PartAssetChoice postAsset;
    PartAssetChoice panelAsset;
    if (!readInputs(command, context, options, outline, postAsset, panelAsset, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const FloorVoid* current = floor == nullptr ? nullptr : findFloorVoid(*floor, options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no floor void " + options.id + "."));
        }
        FloorVoid values = *current;
        applyOptions(options, outline, values);
        putPartAsset(values.postAsset, postAsset);
        putPartAsset(values.panelAsset, panelAsset);
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetFloorVoidCommand>(options.id, values), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), options.id));
    });
}

// Removes a void.
Answer voidRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "void remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveFloorVoidCommand>(options.id); },
        [&](const Plan&, const RemoveFloorVoidCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the voids of every floor, or of one floor with --floor.
Answer voidList(const RunContext& context, const ListOptions& options) {
    const std::string command = "void list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Plan& plan = document.plan();
    if (!options.floor.empty() && findFloor(plan, options.floor) == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no floor " + options.floor + "."));
    }
    Json voids = Json::array();
    for (const Floor& floor : plan.floors) {
        if (!options.floor.empty() && floor.id != options.floor) {
            continue;
        }
        for (const FloorVoid& floorVoid : floor.voids) {
            voids.push_back(voidEntry(document.project(), floor, floorVoid));
        }
    }
    Json result = Json::object();
    result["voids"] = std::move(voids);
    return success(command, std::move(result));
}

// Adds the value options that void add and void set share.
void addValueOptions(CLI::App& sub, EditOptions& options) {
    sub.add_option("--rect", options.rect, "A rectangle on the plan, the edge of the hole: x,y,width,depth in metres.")
        ->type_name("x,y,w,d");
    sub.add_option("--outline", options.points,
                   "A polygon on the plan, the edge of the hole, at least three points, each as x,y in metres.")
        ->type_name("x,y ...")
        ->expected(1, -1);
    sub.add_option("--to-floor", options.toFloor,
                   "The highest floor the void runs up through, for an atrium, or none for this floor only. Default: none.")
        ->type_name("id|none");
    sub.add_option("--railing", options.railing, "A guard rail along the free edges on every floor it opens. Default: on.")
        ->type_name("on|off")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--railing-style", options.railingStyle, "Railing style of the guard rail. See railing styles. Default: glass.")
        ->type_name("id");
    sub.add_option("--railing-height", options.railingHeight,
                   "Height of the guard rail, 0.3 to 3 metres and within the style's own range. Default: 1.")
        ->type_name("metres");
    sub.add_option("--railing-material", options.railingMaterial,
                   "Material id for the posts, rails and shoe, or none for the project's railing default.")
        ->type_name("id");
    sub.add_option("--glass-material", options.glassMaterial, "Material id for glass panels, or none for the project's glass default.")
        ->type_name("id");
    addPartAssetOption(sub, "--post-asset", options.postAsset, "the rail posts, one at every post place");
    addPartAssetOption(sub, "--panel-asset", options.panelAsset, "the rail panels, one in each gap between posts");
}

}

std::vector<CommandSpec> floorVoidCommands() {
    CommandSpec add;
    add.words = {"void", "add"};
    add.description = "Add a hole through a floor for a double height room or an atrium. It opens the floor it is drawn "
                      "on and the ceiling and slab below, and with --to-floor every floor up to that one. A guard rail "
                      "stands along its free edges on every floor it opens, never along a wall.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("--floor", options->floor, "The floor the void opens: the upper floor of a double height room.")
            ->type_name("id")
            ->required();
        addValueOptions(sub, *options);
        return [options](const RunContext& context) { return voidAdd(context, *options); };
    };

    CommandSpec set;
    set.words = {"void", "set"};
    set.description = "Change the outline, the floors, the guard rail or its assets of a floor void.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the floor void.")->type_name("id")->required();
        addValueOptions(sub, *options);
        return [options](const RunContext& context) { return voidSet(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"void", "remove"};
    remove.description = "Remove a floor void, so the floors it opened are whole again.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the floor void.")->type_name("id")->required();
        return [options](const RunContext& context) { return voidRemove(context, *options); };
    };

    CommandSpec list;
    list.words = {"void", "list"};
    list.description = "List the floor voids with their values and the problems the build would report.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Only the voids drawn on this floor.")->type_name("id");
        return [options](const RunContext& context) { return voidList(context, *options); };
    };

    return {add, set, remove, list};
}

}

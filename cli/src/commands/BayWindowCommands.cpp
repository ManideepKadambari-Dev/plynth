#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/BayWindows.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/commands/BayWindowCommands.h>
#include <plynth/core/commands/PartAssetCommands.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

struct EditOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string floor;
    std::string wall;
    std::string side;
    std::optional<double> offset;
    std::optional<double> width;
    std::optional<double> projection;
    std::string shape;
    std::optional<double> angle;
    std::optional<double> base;
    std::optional<double> sill;
    std::optional<double> height;
    std::string toFloor;       // an id, or none
    std::string roof;
    std::optional<double> pitch;
    std::string material;      // an id, or none
    std::string roofMaterial;  // an id, or none
    std::string frameMaterial; // an id, or none
    std::string asset;         // an id, or none
};

struct RemoveOptions {
    std::string project;
    std::string id;
};

struct ListOptions {
    std::string project;
    std::string floor;
};

// A text, or null when it is not set.
Json optionalText(const std::optional<std::string>& value) {
    return value ? Json(*value) : Json(nullptr);
}

// The problems the build would report for the plan, worked out without the library.
std::vector<BuildProblem> planProblems(const Project& project) {
    return makeBuildPlan(project, {}).problems;
}

// The bay window entry: its values and the build problems about it.
Json bayEntry(const Floor& floor, const BayWindow& bay, const std::vector<BuildProblem>& problems) {
    Json entry = Json::object();
    entry["id"] = bay.id;
    entry["floor"] = floor.id;
    entry["wall"] = bay.wall;
    entry["side"] = bay.side ? Json(std::string(wallSideName(*bay.side))) : Json(nullptr);
    entry["offset"] = bay.offset;
    entry["width"] = bay.width;
    entry["projection"] = bay.projection;
    entry["shape"] = bay.shape;
    entry["angle"] = bay.angle;
    entry["base"] = bay.base;
    entry["sill"] = bay.sill;
    entry["height"] = bay.height;
    entry["to_floor"] = optionalText(bay.toFloor);
    entry["roof"] = bay.roofType;
    entry["pitch"] = bay.roofPitch;
    entry["material"] = optionalText(bay.material);
    entry["roof_material"] = optionalText(bay.roofMaterial);
    entry["frame_material"] = optionalText(bay.frameMaterial);
    entry["asset"] = bay.asset ? Json(bay.asset->id) : Json(nullptr);
    Json list = Json::array();
    for (const BuildProblem& problem : problems) {
        if (problem.object != bay.id) {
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

// The bay window entry for an id, read from the changed project.
Json entryFor(const Project& project, const Id& id) {
    const Floor* floor = findFloorContaining(project.plan, id);
    const BayWindow* bay = floor == nullptr ? nullptr : findBayWindow(*floor, id);
    if (bay == nullptr) {
        return Json::object();
    }
    return bayEntry(*floor, *bay, planProblems(project));
}

// Checks one material id against the library. Nothing to check for none or empty.
bool checkOneMaterial(const std::string& command, const RunContext& context, const EditOptions& options, const std::string& id,
                      Answer& failed) {
    if (id.empty() || id == "none") {
        return true;
    }
    if (!checkIdArgument(command, id, failed)) {
        return false;
    }
    OpenedMaterialCatalog opened;
    if (!openMaterialCatalog(command, context, options.library, opened, failed)) {
        return false;
    }
    const MaterialForUse usable = materialForUse(*opened.catalog, id);
    if (!usable.status.ok()) {
        failed = failure(command, usable.status);
        return false;
    }
    return true;
}

// Checks the three material ids.
bool checkMaterials(const std::string& command, const RunContext& context, const EditOptions& options, Answer& failed) {
    return checkOneMaterial(command, context, options, options.material, failed) &&
           checkOneMaterial(command, context, options, options.roofMaterial, failed) &&
           checkOneMaterial(command, context, options, options.frameMaterial, failed);
}

// Reads the library info of the asset a bay window uses: the asset must be in the library and not broken.
bool readAssetInfoFor(const std::string& command, const RunContext& context, const std::string& libraryOption,
                      const std::string& assetId, AssetInfo& info, Answer& failed) {
    OpenedCatalog opened;
    if (!openCatalog(command, context, libraryOption, opened, failed)) {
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
    info = read.info;
    return true;
}

// Makes the PartAsset for the --asset value before anything is opened for writing. chosen stays empty for no --asset and
// for none. False, with failed filled, for an unknown, broken or unmeasured asset.
bool chooseAsset(const std::string& command, const RunContext& context, const EditOptions& options,
                 std::optional<PartAsset>& chosen, Answer& failed) {
    if (options.asset.empty() || options.asset == "none") {
        return true;
    }
    if (!checkIdArgument(command, options.asset, failed)) {
        return false;
    }
    AssetInfo info;
    if (!readAssetInfoFor(command, context, options.library, options.asset, info, failed)) {
        return false;
    }
    chosen = partAssetFor(info);
    if (!chosen) {
        failed = failure(command, fail(ErrorCode::InvalidValue,
                                       "The asset " + options.asset + " has no size yet, so it cannot be fitted."));
        return false;
    }
    return true;
}

// Says whether any value option was given, for bay set.
bool anyValue(const EditOptions& options) {
    return !options.wall.empty() || !options.side.empty() || options.offset || options.width || options.projection ||
           !options.shape.empty() || options.angle || options.base || options.sill || options.height ||
           !options.toFloor.empty() || !options.roof.empty() || options.pitch || !options.material.empty() ||
           !options.roofMaterial.empty() || !options.frameMaterial.empty() || !options.asset.empty();
}

// Puts a material option into an optional id: none clears it, empty leaves it.
void applyMaterial(const std::string& option, std::optional<std::string>& target) {
    if (option == "none") {
        target.reset();
    } else if (!option.empty()) {
        target = option;
    }
}

// Puts the options that were given into a bay window. False, with failed filled, for a side that cannot be read or an
// angle on a shape that has none.
bool applyOptions(const std::string& command, const EditOptions& options, BayWindow& bay, Answer& failed) {
    if (!options.wall.empty()) {
        bay.wall = options.wall;
    }
    if (options.side == "auto") {
        bay.side.reset();
    } else if (!options.side.empty()) {
        const std::optional<WallSide> side = wallSideFromName(options.side);
        if (!side) {
            failed = badArguments(command, "bad_arguments", "--side is left, right or auto.");
            return false;
        }
        bay.side = *side;
    }
    if (options.offset) {
        bay.offset = *options.offset;
    }
    if (options.width) {
        bay.width = *options.width;
    }
    if (options.projection) {
        bay.projection = *options.projection;
    }
    if (!options.shape.empty()) {
        bay.shape = options.shape;
    }
    if (options.angle) {
        bay.angle = *options.angle;
        const BayShape* shape = findBayShape(bay.shape);
        if (shape != nullptr && !shape->usesAngle()) {
            failed = badArguments(command, "bad_arguments", "The shape " + bay.shape + " takes no --angle.");
            return false;
        }
    }
    if (options.base) {
        bay.base = *options.base;
    }
    if (options.sill) {
        bay.sill = *options.sill;
    }
    if (options.height) {
        bay.height = *options.height;
    }
    if (options.toFloor == "none") {
        bay.toFloor.reset();
    } else if (!options.toFloor.empty()) {
        bay.toFloor = options.toFloor;
    }
    if (!options.roof.empty()) {
        bay.roofType = options.roof;
    }
    if (options.pitch) {
        bay.roofPitch = *options.pitch;
    }
    applyMaterial(options.material, bay.material);
    applyMaterial(options.roofMaterial, bay.roofMaterial);
    applyMaterial(options.frameMaterial, bay.frameMaterial);
    return true;
}

// Adds a bay window on a wall. Options left out take the bay window defaults, with the offset at the middle of the wall.
Answer bayAdd(const RunContext& context, const EditOptions& options) {
    const std::string command = "bay add";
    Answer failed;
    BayWindow probe;
    std::optional<PartAsset> chosen;
    if (!applyOptions(command, options, probe, failed) || !checkMaterials(command, context, options, failed) ||
        !chooseAsset(command, context, options, chosen, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = options.floor.empty() ? findFloorContaining(document.plan(), options.wall)
                                                   : findFloor(document.plan(), options.floor);
        if (!options.floor.empty() && floor == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no floor " + options.floor + "."));
        }
        const Wall* wall = floor == nullptr ? nullptr : findWall(*floor, options.wall);
        if (wall == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no wall " + options.wall + "."));
        }
        const double middle = wallCurve(*floor, *wall).length / 2.0;
        BayWindow bay = defaultBayWindow(options.wall, options.offset.value_or(middle));
        Answer refused;
        if (!applyOptions(command, options, bay, refused)) {
            return refused;
        }
        if (chosen) {
            bay.asset = chosen;
        }
        auto added = std::make_unique<AddBayWindowCommand>(floor->id, bay);
        const AddBayWindowCommand* raw = added.get();
        if (!runCommand(command, document, std::move(added), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), raw->newBayWindowId()));
    });
}

// Changes the values of a bay window as one step, with the asset swap in the same step. What is left out stays.
Answer baySet(const RunContext& context, const EditOptions& options) {
    const std::string command = "bay set";
    if (!anyValue(options)) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --wall, --side, --offset, --width, --projection, --shape, --angle, "
                            "--base, --sill, --height, --to-floor, --roof, --pitch, --material, --roof-material, "
                            "--frame-material and --asset.");
    }
    Answer failed;
    BayWindow probe;
    std::optional<PartAsset> chosen;
    if (!applyOptions(command, options, probe, failed) || !checkMaterials(command, context, options, failed) ||
        !chooseAsset(command, context, options, chosen, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const BayWindow* current = floor == nullptr ? nullptr : findBayWindow(*floor, options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no bay window " + options.id + "."));
        }
        BayWindow values = *current;
        Answer refused;
        if (!applyOptions(command, options, values, refused)) {
            return refused;
        }
        auto group = std::make_unique<CommandGroup>("Change bay window");
        group->add(std::make_unique<SetBayWindowCommand>(options.id, values));
        if (!options.asset.empty()) {
            group->add(std::make_unique<SetPartAssetCommand>(options.id, "bay", chosen));
        }
        if (!runCommand(command, document, std::move(group), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), options.id));
    });
}

// Removes a bay window.
Answer bayRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "bay remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveBayWindowCommand>(options.id); },
        [&](const Plan&, const RemoveBayWindowCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the bay windows of every floor, or of one floor with --floor.
Answer bayList(const RunContext& context, const ListOptions& options) {
    const std::string command = "bay list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Plan& plan = document.plan();
    if (!options.floor.empty() && findFloor(plan, options.floor) == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no floor " + options.floor + "."));
    }
    bool any = false;
    for (const Floor& floor : plan.floors) {
        any = any || !floor.bayWindows.empty();
    }
    const std::vector<BuildProblem> problems = any ? planProblems(document.project()) : std::vector<BuildProblem>{};
    Json bays = Json::array();
    for (const Floor& floor : plan.floors) {
        if (!options.floor.empty() && floor.id != options.floor) {
            continue;
        }
        for (const BayWindow& bay : floor.bayWindows) {
            bays.push_back(bayEntry(floor, bay, problems));
        }
    }
    Json result = Json::object();
    result["bays"] = std::move(bays);
    return success(command, std::move(result));
}

// Adds the value options that bay add and bay set share.
void addValueOptions(CLI::App& sub, EditOptions& options, bool adding) {
    auto* wall = sub.add_option("--wall", options.wall, "Id of the straight wall the bay window stands out from.")->type_name("id");
    if (adding) {
        wall->required();
        sub.add_option("--floor", options.floor, "Id of the floor. Default: the floor the wall is on.")->type_name("id");
    }
    sub.add_option("--offset", options.offset,
                   adding ? "Distance from the wall's first point to the centre of the bay, along the wall, in metres. "
                            "Default: the middle of the wall."
                          : "Distance from the wall's first point to the centre of the bay, along the wall, in metres.")
        ->type_name("metres");
    sub.add_option("--width", options.width,
                   adding ? "Width at the wall, 0.6 to 8 metres. Default: 2.4." : "Width at the wall, 0.6 to 8 metres.")
        ->type_name("metres");
    sub.add_option("--projection", options.projection,
                   adding ? "How far it stands out from the wall, 0.2 to 3 metres. Default: 0.8."
                          : "How far it stands out from the wall, 0.2 to 3 metres.")
        ->type_name("metres");
    sub.add_option("--shape", options.shape,
                   adding ? "Shape id. Run 'bay shapes' to list them. Default: canted."
                          : "Shape id. Run 'bay shapes' to list them.")
        ->type_name("id");
    sub.add_option("--angle", options.angle,
                   adding ? "Angle of the side panes from the wall, 5 to 85 degrees, for shapes that use it. Default: 45."
                          : "Angle of the side panes from the wall, 5 to 85 degrees, for shapes that use it.")
        ->type_name("degrees");
    sub.add_option("--base", options.base,
                   adding ? "Bottom of the bay above the floor, 0 to 10 metres. Above 0 makes an oriel with a soffit. Default: 0."
                          : "Bottom of the bay above the floor, 0 to 10 metres. Above 0 makes an oriel with a soffit.")
        ->type_name("metres");
    sub.add_option("--sill", options.sill,
                   adding ? "Bottom of the glass above the bay's base, 0 to 3 metres. Default: 0.5."
                          : "Bottom of the glass above the bay's base, 0 to 3 metres.")
        ->type_name("metres");
    sub.add_option("--height", options.height,
                   adding ? "Height of the glass on each floor, 0.3 to 6 metres. Default: 1.6."
                          : "Height of the glass on each floor, 0.3 to 6 metres.")
        ->type_name("metres");
    sub.add_option("--to-floor", options.toFloor,
                   adding ? "Id of the highest floor the bay runs through. Default: its own floor only."
                          : "Id of the highest floor the bay runs through, or none for its own floor only.")
        ->type_name(adding ? "id" : "id|none");
    sub.add_option("--roof", options.roof,
                   adding ? "Roof type id of the bay's roof; flat gives a sill top. Run 'roof types' to list them. Default: hip."
                          : "Roof type id of the bay's roof; flat gives a sill top. Run 'roof types' to list them.")
        ->type_name("id");
    sub.add_option("--pitch", options.pitch,
                   adding ? "Pitch of the bay's roof, 0 to 75 degrees. Default: 30." : "Pitch of the bay's roof, 0 to 75 degrees.")
        ->type_name("degrees");
    sub.add_option("--side", options.side,
                   adding ? "Which face of the wall the bay stands on: left or right, as seen from the wall's first point "
                            "toward its second. Default: auto, the face that looks into no room."
                          : "Which face of the wall the bay stands on: left or right, or auto for the face that looks into "
                            "no room.")
        ->type_name(adding ? "left|right" : "left|right|auto")
        ->check(CLI::IsMember(adding ? std::vector<std::string>{"left", "right"}
                                     : std::vector<std::string>{"left", "right", "auto"}));
    sub.add_option("--material", options.material,
                   adding ? "Material id of the bay's walls." : "Material id of the bay's walls, or none for the project's wall default.")
        ->type_name(adding ? "id" : "id|none");
    sub.add_option("--roof-material", options.roofMaterial,
                   adding ? "Material id of the bay's roof covering."
                          : "Material id of the bay's roof covering, or none for the project's roof default.")
        ->type_name(adding ? "id" : "id|none");
    sub.add_option("--frame-material", options.frameMaterial,
                   adding ? "Material id of the frames, mullions and rails."
                          : "Material id of the frames, mullions and rails, or none for the project's frame default.")
        ->type_name(adding ? "id" : "id|none");
    sub.add_option("--asset", options.asset,
                   adding ? "A library asset id to use for the whole bay instead of Plynth's own. Plynth's bay is built when "
                            "the asset cannot fit."
                          : "A library asset id to use for the whole bay instead of Plynth's own, or none to build Plynth's "
                            "bay again.")
        ->type_name(adding ? "asset" : "asset|none");
}

// Lists the registered bay shapes.
Answer bayShapes() {
    Json shapes = Json::array();
    for (const BayShape* shape : allBayShapes()) {
        Json item = Json::object();
        item["id"] = std::string(shape->id());
        item["name"] = std::string(shape->name());
        item["uses_angle"] = shape->usesAngle();
        shapes.push_back(std::move(item));
    }
    Json result = Json::object();
    result["shapes"] = std::move(shapes);
    return success("bay shapes", std::move(result));
}

}

std::vector<CommandSpec> bayWindowCommands() {
    CommandSpec add;
    add.words = {"bay", "add"};
    add.description = "Add a bay window that stands out from a wall. Pick a shape with --shape (canted, box or bow), its size, "
                      "its roof and how many floors it runs through.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        addValueOptions(sub, *options, true);
        return [options](const RunContext& context) { return bayAdd(context, *options); };
    };

    CommandSpec set;
    set.words = {"bay", "set"};
    set.description = "Change the wall, place, size, shape, roof, materials or asset of a bay window.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the bay window.")->type_name("id")->required();
        addValueOptions(sub, *options, false);
        return [options](const RunContext& context) { return baySet(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"bay", "remove"};
    remove.description = "Remove a bay window.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the bay window.")->type_name("id")->required();
        return [options](const RunContext& context) { return bayRemove(context, *options); };
    };

    CommandSpec list;
    list.words = {"bay", "list"};
    list.description = "List the bay windows with their values and the problems the build would report.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Only the bay windows of this floor.")->type_name("id");
        return [options](const RunContext& context) { return bayList(context, *options); };
    };

    CommandSpec shapes;
    shapes.words = {"bay", "shapes"};
    shapes.description = "List the bay window shapes.";
    shapes.setup = [](CLI::App&) -> Handler { return [](const RunContext&) { return bayShapes(); }; };

    return {add, set, remove, list, shapes};
}

}

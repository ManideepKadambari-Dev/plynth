#include "../CatalogCommon.h"
#include "../Common.h"
#include "../PartAssetCommon.h"

#include <plynth/core/BelowGround.h>
#include <plynth/core/BuildGeometry.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/commands/LightWellCommands.h>

#include <algorithm>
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
    std::string rect;     // x,y,width,depth
    std::string depth;    // metres, or none
    std::optional<double> wallThickness;
    std::string grating;  // on or off
    std::string material; // an id, or none
    std::string gratingAsset; // a catalog asset id, or none
};

struct RemoveOptions {
    std::string project;
    std::string id;
};

struct ListOptions {
    std::string project;
    std::string floor;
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
        outline = std::vector<PlanXY>{{n[0], n[1]}, {n[0] + n[2], n[1]}, {n[0] + n[2], n[1] + n[3]}, {n[0], n[1] + n[3]}};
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

// Reads the --depth value: none, or a number of metres. False for anything else.
bool parseDepth(const std::string& text, std::optional<double>& depth) {
    if (text == "none") {
        depth.reset();
        return true;
    }
    try {
        std::size_t used = 0;
        const double value = std::stod(text, &used);
        if (used != text.size() || !std::isfinite(value)) {
            return false;
        }
        depth = value;
    } catch (const std::exception&) {
        return false;
    }
    return true;
}

// The light well entry: its values, where its pit floor is, whether it is built and the problems the build reports.
Json wellEntry(const Plan& plan, const Floor& floor, const LightWell& well, const std::vector<BuildProblem>& problems) {
    Json entry = Json::object();
    entry["id"] = well.id;
    entry["floor"] = floor.id;
    Json outline = Json::array();
    for (const PlanXY& point : well.outline) {
        Json pair = Json::array();
        pair.push_back(point.x);
        pair.push_back(point.y);
        outline.push_back(std::move(pair));
    }
    entry["outline"] = std::move(outline);
    entry["depth"] = well.depth ? Json(*well.depth) : Json(nullptr);
    entry["wall_thickness"] = well.wallThickness;
    entry["grating"] = well.grating;
    entry["grating_asset"] = partAssetJson(well.gratingAsset);
    entry["material"] = well.material ? Json(*well.material) : Json(nullptr);
    const std::optional<std::size_t> index = floorIndex(plan, floor.id);
    const std::vector<double> levels = floorElevations(plan);
    const double level = index && *index < levels.size() ? levels[*index] : 0.0;
    entry["bottom"] = rounded(lightWellBottom(well, level));
    const std::vector<const LightWell*> built = builtLightWells(plan, floor);
    entry["built"] = std::any_of(built.begin(), built.end(), [&](const LightWell* w) { return w->id == well.id; });
    Json list = Json::array();
    for (const BuildProblem& problem : problems) {
        if (problem.object != well.id) {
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

// The light well entry for an id, read from the changed project. The build problems are worked out without the library.
Json entryFor(const Project& project, const Id& id) {
    const Floor* floor = findFloorContaining(project.plan, id);
    const LightWell* well = floor == nullptr ? nullptr : findLightWell(*floor, id);
    if (well == nullptr) {
        return Json::object();
    }
    return wellEntry(project.plan, *floor, *well, makeBuildPlan(project, {}).problems);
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

// Puts the options that were given into a light well. False, with failed filled, for values that cannot be read.
bool applyOptions(const std::string& command, const EditOptions& options, const std::optional<std::vector<PlanXY>>& outline,
                  LightWell& well, Answer& failed) {
    if (outline) {
        well.outline = *outline;
    }
    if (!options.depth.empty() && !parseDepth(options.depth, well.depth)) {
        failed = badArguments(command, "bad_arguments", "--depth is a number of metres, or none.");
        return false;
    }
    if (options.wallThickness) {
        well.wallThickness = *options.wallThickness;
    }
    if (!options.grating.empty()) {
        well.grating = options.grating == "on";
    }
    if (options.material == "none") {
        well.material.reset();
    } else if (!options.material.empty()) {
        well.material = options.material;
    }
    return true;
}

// Adds a light well to a floor. It needs an outline; the floor defaults to the first one.
Answer wellAdd(const RunContext& context, const EditOptions& options) {
    const std::string command = "lightwell add";
    Answer failed;
    std::optional<std::vector<PlanXY>> outline;
    PartAssetChoice gratingAsset;
    if (!readOutline(command, options, outline, failed) || !checkMaterial(command, context, options, failed) ||
        !choosePartAsset(command, context, options.library, "--grating-asset", options.gratingAsset, gratingAsset, failed)) {
        return failed;
    }
    if (!outline) {
        return badArguments(command, "bad_arguments", "Give the outline with --rect x,y,width,depth or --points.");
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer refused;
        const Floor* floor = resolveFloor(command, document.plan(), options.floor, refused);
        if (floor == nullptr) {
            return refused;
        }
        LightWell well;
        if (!applyOptions(command, options, outline, well, refused)) {
            return refused;
        }
        putPartAsset(well.gratingAsset, gratingAsset);
        auto added = std::make_unique<AddLightWellCommand>(floor->id, well);
        const AddLightWellCommand* raw = added.get();
        if (!runCommand(command, document, std::move(added), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), raw->newLightWellId()));
    });
}

// Changes the values of a light well as one step. What is left out stays.
Answer wellSet(const RunContext& context, const EditOptions& options) {
    const std::string command = "lightwell set";
    if (options.points.empty() && options.rect.empty() && options.depth.empty() && !options.wallThickness &&
        options.grating.empty() && options.material.empty() && options.gratingAsset.empty()) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --rect, --points, --depth, --wall-thickness, --grating, --material and "
                            "--grating-asset.");
    }
    Answer failed;
    std::optional<std::vector<PlanXY>> outline;
    PartAssetChoice gratingAsset;
    if (!readOutline(command, options, outline, failed) || !checkMaterial(command, context, options, failed) ||
        !choosePartAsset(command, context, options.library, "--grating-asset", options.gratingAsset, gratingAsset, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const LightWell* current = floor == nullptr ? nullptr : findLightWell(*floor, options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no light well " + options.id + "."));
        }
        LightWell values = *current;
        putPartAsset(values.gratingAsset, gratingAsset);
        Answer refused;
        if (!applyOptions(command, options, outline, values, refused) ||
            !runCommand(command, document, std::make_unique<SetLightWellCommand>(options.id, values), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), options.id));
    });
}

// Removes a light well.
Answer wellRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "lightwell remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveLightWellCommand>(options.id); },
        [&](const Plan&, const RemoveLightWellCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the light wells of every floor, or of one floor with --floor.
Answer wellList(const RunContext& context, const ListOptions& options) {
    const std::string command = "lightwell list";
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
        any = any || !floor.lightWells.empty();
    }
    const std::vector<BuildProblem> problems = any ? makeBuildPlan(document.project(), {}).problems : std::vector<BuildProblem>{};
    Json wells = Json::array();
    for (const Floor& floor : plan.floors) {
        if (!options.floor.empty() && floor.id != options.floor) {
            continue;
        }
        for (const LightWell& well : floor.lightWells) {
            wells.push_back(wellEntry(plan, floor, well, problems));
        }
    }
    Json result = Json::object();
    result["light_wells"] = std::move(wells);
    return success(command, std::move(result));
}

// Adds the value options that lightwell add and lightwell set share.
void addValueOptions(CLI::App& sub, EditOptions& options, bool adding) {
    sub.add_option("--rect", options.rect, "A rectangle on the plan, the inside edge of the retaining walls: x,y,width,depth in metres.")
        ->type_name("x,y,w,d");
    sub.add_option("--points", options.points,
                   "A polygon on the plan, the inside edge of the retaining walls, at least three points, each as x,y in metres.")
        ->type_name("x,y ...")
        ->expected(1, -1);
    sub.add_option("--depth", options.depth,
                   adding ? "How far below ground the pit floor is, 0.2 to 30 metres, or none for the level of the floor. Default: none."
                          : "How far below ground the pit floor is, 0.2 to 30 metres, or none for the level of the floor.")
        ->type_name("metres|none");
    sub.add_option("--wall-thickness", options.wallThickness, "Thickness of the retaining walls, 0.05 to 1 metre. Default: 0.2.")
        ->type_name("metres");
    sub.add_option("--grating", options.grating, "Bars across the top of the well. Default: off.")
        ->type_name("on|off")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--material", options.material, "Material id for the pit floor and walls, or none for the project's foundation default.")
        ->type_name("id");
    addPartAssetOption(sub, "--grating-asset", options.gratingAsset, "the grating, over the top of the well (with --grating on)");
}

}

std::vector<CommandSpec> lightWellCommands() {
    CommandSpec add;
    add.words = {"lightwell", "add"};
    add.description = "Add a light well beside a floor below ground: an area dug from ground level down to that floor, with "
                      "retaining walls, so rooms below ground get daylight and windows there look onto air. The ground is "
                      "cut round it. On a floor that is not below ground it is left out and the build says why.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("--floor", options->floor, "The floor below ground the well belongs to. Default: the first floor.")
            ->type_name("id");
        addValueOptions(sub, *options, true);
        return [options](const RunContext& context) { return wellAdd(context, *options); };
    };

    CommandSpec set;
    set.words = {"lightwell", "set"};
    set.description = "Change the outline, depth, wall thickness, grating or material of a light well.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the light well.")->type_name("id")->required();
        addValueOptions(sub, *options, false);
        return [options](const RunContext& context) { return wellSet(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"lightwell", "remove"};
    remove.description = "Remove a light well.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the light well.")->type_name("id")->required();
        return [options](const RunContext& context) { return wellRemove(context, *options); };
    };

    CommandSpec list;
    list.words = {"lightwell", "list"};
    list.description = "List the light wells with their values, the height of their pit floor and the problems the build would report.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Only the light wells of this floor.")->type_name("id");
        return [options](const RunContext& context) { return wellList(context, *options); };
    };

    return {add, set, remove, list};
}

}

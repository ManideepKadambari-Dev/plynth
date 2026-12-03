#include "../CatalogCommon.h"
#include "../Common.h"
#include "../PartAssetCommon.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/Awnings.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/commands/AwningCommands.h>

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
    std::string wall;
    std::string side;
    std::optional<double> start;
    std::optional<double> end;
    bool fullLength = false;
    std::optional<double> height;
    std::optional<double> projection;
    std::optional<double> pitch;
    std::optional<double> valance;
    std::string style;
    std::string material;      // an id, or none
    std::string frameMaterial; // an id, or none
    std::string asset;         // a catalog asset id, or none
};

struct RemoveOptions {
    std::string project;
    std::string id;
};

struct ListOptions {
    std::string project;
    std::string floor;
};

// A number, or null when it is not set.
Json optionalNumber(const std::optional<double>& value) {
    return value ? Json(*value) : Json(nullptr);
}

// The problems the build would report for the plan, worked out without the library.
std::vector<BuildProblem> planProblems(const Project& project) {
    return makeBuildPlan(project, {}).problems;
}

// The awning entry: its values and the build problems about it.
Json awningEntry(const Floor& floor, const Awning& awning, const std::vector<BuildProblem>& problems) {
    Json entry = Json::object();
    entry["id"] = awning.id;
    entry["floor"] = floor.id;
    entry["wall"] = awning.wall;
    entry["side"] = std::string(wallSideName(awning.side));
    entry["start"] = optionalNumber(awning.start);
    entry["end"] = optionalNumber(awning.end);
    entry["height"] = awning.height;
    entry["projection"] = awning.projection;
    entry["pitch"] = awning.pitch;
    entry["valance"] = awning.valance;
    entry["style"] = awning.style;
    entry["material"] = awning.material ? Json(*awning.material) : Json(nullptr);
    entry["asset"] = partAssetJson(awning.asset);
    entry["frame_material"] = awning.frameMaterial ? Json(*awning.frameMaterial) : Json(nullptr);
    Json list = Json::array();
    for (const BuildProblem& problem : problems) {
        if (problem.object != awning.id) {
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

// The awning entry for an id, read from the changed project.
Json entryFor(const Project& project, const Id& id) {
    const Floor* floor = findFloorContaining(project.plan, id);
    const Awning* awning = floor == nullptr ? nullptr : findAwning(*floor, id);
    if (awning == nullptr) {
        return Json::object();
    }
    return awningEntry(*floor, *awning, planProblems(project));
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

// Checks both material ids.
bool checkMaterial(const std::string& command, const RunContext& context, const EditOptions& options, Answer& failed) {
    return checkOneMaterial(command, context, options, options.material, failed) &&
           checkOneMaterial(command, context, options, options.frameMaterial, failed);
}

// Says whether any value option was given, for awning set.
bool anyValue(const EditOptions& options) {
    return !options.wall.empty() || !options.side.empty() || options.start || options.end || options.fullLength ||
           options.height || options.projection || options.pitch || options.valance || !options.style.empty() ||
           !options.material.empty() || !options.frameMaterial.empty() || !options.asset.empty();
}

// Puts the options that were given into an awning. False, with failed filled, for a side that cannot be read.
bool applyOptions(const std::string& command, const EditOptions& options, Awning& awning, Answer& failed) {
    if (!options.wall.empty()) {
        awning.wall = options.wall;
    }
    if (!options.side.empty()) {
        const std::optional<WallSide> side = wallSideFromName(options.side);
        if (!side) {
            failed = badArguments(command, "bad_arguments", "--side is left or right.");
            return false;
        }
        awning.side = *side;
    }
    if (options.fullLength) {
        awning.start.reset();
        awning.end.reset();
    }
    if (options.start) {
        awning.start = *options.start;
    }
    if (options.end) {
        awning.end = *options.end;
    }
    if (options.height) {
        awning.height = *options.height;
    }
    if (options.projection) {
        awning.projection = *options.projection;
    }
    if (options.pitch) {
        awning.pitch = *options.pitch;
    }
    if (options.valance) {
        awning.valance = *options.valance;
    }
    if (!options.style.empty()) {
        awning.style = options.style;
    }
    if (options.material == "none") {
        awning.material.reset();
    } else if (!options.material.empty()) {
        awning.material = options.material;
    }
    if (options.frameMaterial == "none") {
        awning.frameMaterial.reset();
    } else if (!options.frameMaterial.empty()) {
        awning.frameMaterial = options.frameMaterial;
    }
    return true;
}

// Adds a awning in front of a wall. Options left out take the awning defaults.
Answer awningAdd(const RunContext& context, const EditOptions& options) {
    const std::string command = "awning add";
    Awning awning;
    Answer failed;
    PartAssetChoice asset;
    if (!applyOptions(command, options, awning, failed) || !checkMaterial(command, context, options, failed) ||
        !choosePartAsset(command, context, options.library, "--asset", options.asset, asset, failed)) {
        return failed;
    }
    putPartAsset(awning.asset, asset);
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.wall);
        if (floor == nullptr || findWall(*floor, options.wall) == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no wall " + options.wall + "."));
        }
        auto added = std::make_unique<AddAwningCommand>(floor->id, awning);
        const AddAwningCommand* raw = added.get();
        Answer refused;
        if (!runCommand(command, document, std::move(added), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), raw->newAwningId()));
    });
}

// Changes the values of a awning as one step. What is left out stays.
Answer awningSet(const RunContext& context, const EditOptions& options) {
    const std::string command = "awning set";
    if (!anyValue(options)) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --wall, --side, --start, --end, --full-length, --height, --projection, "
                            "--pitch, --valance, --style, --material, --frame-material and --asset.");
    }
    Answer failed;
    Awning probe;
    PartAssetChoice asset;
    if (!applyOptions(command, options, probe, failed) || !checkMaterial(command, context, options, failed) ||
        !choosePartAsset(command, context, options.library, "--asset", options.asset, asset, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const Awning* current = floor == nullptr ? nullptr : findAwning(*floor, options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no awning " + options.id + "."));
        }
        Awning values = *current;
        putPartAsset(values.asset, asset);
        Answer refused;
        if (!applyOptions(command, options, values, refused) ||
            !runCommand(command, document, std::make_unique<SetAwningCommand>(options.id, values), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), options.id));
    });
}

// Removes a awning.
Answer awningRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "awning remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveAwningCommand>(options.id); },
        [&](const Plan&, const RemoveAwningCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the awnings of every floor, or of one floor with --floor.
Answer awningList(const RunContext& context, const ListOptions& options) {
    const std::string command = "awning list";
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
        any = any || !floor.awnings.empty();
    }
    const std::vector<BuildProblem> problems = any ? planProblems(document.project()) : std::vector<BuildProblem>{};
    Json awnings = Json::array();
    for (const Floor& floor : plan.floors) {
        if (!options.floor.empty() && floor.id != options.floor) {
            continue;
        }
        for (const Awning& awning : floor.awnings) {
            awnings.push_back(awningEntry(floor, awning, problems));
        }
    }
    Json result = Json::object();
    result["awnings"] = std::move(awnings);
    return success(command, std::move(result));
}

// Adds the value options that awning add and awning set share.
void addValueOptions(CLI::App& sub, EditOptions& options, bool adding) {
    auto* wall = sub.add_option("--wall", options.wall, "Id of the wall the awning is fixed to.")->type_name("id");
    if (adding) {
        wall->required();
    }
    sub.add_option("--side", options.side,
                   adding ? "Which face of the wall: left or right, as seen from its first point toward its second. "
                            "Default: right."
                          : "Which face of the wall: left or right.")
        ->type_name("left|right");
    sub.add_option("--start", options.start, "Where the awning starts along the wall, metres. Default: the wall's start.")
        ->type_name("metres");
    sub.add_option("--end", options.end, "Where the awning ends along the wall, metres. Default: the wall's end.")
        ->type_name("metres");
    if (!adding) {
        sub.add_flag("--full-length", options.fullLength, "Run the awning the whole length of the wall.");
    }
    sub.add_option("--height", options.height,
                   adding ? "Height where it meets the wall, above the floor, 0.5 to 20 metres. Default: 2.4."
                          : "Height where it meets the wall, above the floor, 0.5 to 20 metres.")
        ->type_name("metres");
    sub.add_option("--projection", options.projection,
                   adding ? "How far it stands out from the wall, 0.2 to 4 metres. Default: 1.2."
                          : "How far it stands out from the wall, 0.2 to 4 metres.")
        ->type_name("metres");
    sub.add_option("--pitch", options.pitch,
                   adding ? "How steeply it falls toward the front, 0 to 60 degrees. Default: 20."
                          : "How steeply it falls toward the front, 0 to 60 degrees.")
        ->type_name("degrees");
    sub.add_option("--valance", options.valance,
                   adding ? "Depth of the hanging strip at the front, 0 to 1 metre. Default: 0.2."
                          : "Depth of the hanging strip at the front, 0 to 1 metre.")
        ->type_name("metres");
    sub.add_option("--style", options.style, "Awning style id. Run 'awning styles' to list them. Default: sloped.")
        ->type_name("id");
    sub.add_option("--material", options.material, "Material id of the cloth, or none for the project's neutral look.")
        ->type_name("id");
    sub.add_option("--frame-material", options.frameMaterial, "Material id of the frame, or none for the project's frame default.")
        ->type_name("id");
    addPartAssetOption(sub, "--asset", options.asset, "the whole awning, over its span, projection and drop");
}

// Lists the registered awning styles.
Answer awningStyles() {
    Json styles = Json::array();
    for (const AwningStyle* style : allAwningStyles()) {
        Json item = Json::object();
        item["id"] = std::string(style->id());
        item["name"] = std::string(style->name());
        styles.push_back(std::move(item));
    }
    Json result = Json::object();
    result["styles"] = std::move(styles);
    return success("awning styles", std::move(result));
}

}

std::vector<CommandSpec> awningCommands() {
    CommandSpec add;
    add.words = {"awning", "add"};
    add.description = "Add an awning on a wall face, for example over a shop front or a door. Pick a style with --style "
                      "(sloped, box or dome), its height, how far it stands out and its range along the wall.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        addValueOptions(sub, *options, true);
        return [options](const RunContext& context) { return awningAdd(context, *options); };
    };

    CommandSpec set;
    set.words = {"awning", "set"};
    set.description = "Change the wall, range, size, style or materials of an awning.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the awning.")->type_name("id")->required();
        addValueOptions(sub, *options, false);
        return [options](const RunContext& context) { return awningSet(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"awning", "remove"};
    remove.description = "Remove an awning.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the awning.")->type_name("id")->required();
        return [options](const RunContext& context) { return awningRemove(context, *options); };
    };

    CommandSpec list;
    list.words = {"awning", "list"};
    list.description = "List the awnings with their values and the problems the build would report.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Only the awnings of this floor.")->type_name("id");
        return [options](const RunContext& context) { return awningList(context, *options); };
    };

    CommandSpec styles;
    styles.words = {"awning", "styles"};
    styles.description = "List the awning styles.";
    styles.setup = [](CLI::App&) -> Handler { return [](const RunContext&) { return awningStyles(); }; };

    return {add, set, remove, list, styles};
}

}

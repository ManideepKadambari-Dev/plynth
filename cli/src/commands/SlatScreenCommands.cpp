#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/SlatScreens.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/commands/SlatScreenCommands.h>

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
    std::optional<double> offset;
    std::optional<double> bottom;
    std::optional<double> top;
    bool fullHeight = false;
    std::optional<double> slatWidth;
    std::optional<double> slatDepth;
    std::optional<double> gap;
    std::string direction;
    std::string material; // an id, or none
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

// The screen entry: its values, how many slats it has and the build problems about it.
Json screenEntry(const Floor& floor, const SlatScreen& screen, const std::vector<BuildProblem>& problems) {
    Json entry = Json::object();
    entry["id"] = screen.id;
    entry["floor"] = floor.id;
    entry["wall"] = screen.wall;
    entry["side"] = std::string(wallSideName(screen.side));
    entry["start"] = optionalNumber(screen.start);
    entry["end"] = optionalNumber(screen.end);
    entry["offset"] = screen.offset;
    entry["bottom"] = screen.bottom;
    entry["top"] = optionalNumber(screen.top);
    entry["slat_width"] = screen.slatWidth;
    entry["slat_depth"] = screen.slatDepth;
    entry["gap"] = screen.gap;
    entry["direction"] = screen.direction;
    entry["material"] = screen.material ? Json(*screen.material) : Json(nullptr);
    int slats = 0;
    if (const Wall* wall = findWall(floor, screen.wall)) {
        slats = static_cast<int>(layoutSlats(screen, wallLength(floor, *wall), wallHeight(floor, *wall)).slats.size());
    }
    entry["slats"] = slats;
    Json list = Json::array();
    for (const BuildProblem& problem : problems) {
        if (problem.object != screen.id) {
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

// The screen entry for an id, read from the changed project.
Json entryFor(const Project& project, const Id& id) {
    const Floor* floor = findFloorContaining(project.plan, id);
    const SlatScreen* screen = floor == nullptr ? nullptr : findSlatScreen(*floor, id);
    if (screen == nullptr) {
        return Json::object();
    }
    return screenEntry(*floor, *screen, planProblems(project));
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

// Says whether any value option was given, for slat-screen set.
bool anyValue(const EditOptions& options) {
    return !options.wall.empty() || !options.side.empty() || options.start || options.end || options.fullLength ||
           options.offset || options.bottom || options.top || options.fullHeight || options.slatWidth ||
           options.slatDepth || options.gap || !options.direction.empty() || !options.material.empty();
}

// Puts the options that were given into a screen. False, with failed filled, for a side that cannot be read.
bool applyOptions(const std::string& command, const EditOptions& options, SlatScreen& screen, Answer& failed) {
    if (!options.wall.empty()) {
        screen.wall = options.wall;
    }
    if (!options.side.empty()) {
        const std::optional<WallSide> side = wallSideFromName(options.side);
        if (!side) {
            failed = badArguments(command, "bad_arguments", "--side is left or right.");
            return false;
        }
        screen.side = *side;
    }
    if (options.fullLength) {
        screen.start.reset();
        screen.end.reset();
    }
    if (options.start) {
        screen.start = *options.start;
    }
    if (options.end) {
        screen.end = *options.end;
    }
    if (options.offset) {
        screen.offset = *options.offset;
    }
    if (options.bottom) {
        screen.bottom = *options.bottom;
    }
    if (options.fullHeight) {
        screen.top.reset();
    }
    if (options.top) {
        screen.top = *options.top;
    }
    if (options.slatWidth) {
        screen.slatWidth = *options.slatWidth;
    }
    if (options.slatDepth) {
        screen.slatDepth = *options.slatDepth;
    }
    if (options.gap) {
        screen.gap = *options.gap;
    }
    if (!options.direction.empty()) {
        screen.direction = options.direction;
    }
    if (options.material == "none") {
        screen.material.reset();
    } else if (!options.material.empty()) {
        screen.material = options.material;
    }
    return true;
}

// Adds a screen in front of a wall. Options left out take the screen defaults.
Answer screenAdd(const RunContext& context, const EditOptions& options) {
    const std::string command = "slat-screen add";
    SlatScreen screen;
    Answer failed;
    if (!applyOptions(command, options, screen, failed) || !checkMaterial(command, context, options, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.wall);
        if (floor == nullptr || findWall(*floor, options.wall) == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no wall " + options.wall + "."));
        }
        auto added = std::make_unique<AddSlatScreenCommand>(floor->id, screen);
        const AddSlatScreenCommand* raw = added.get();
        Answer refused;
        if (!runCommand(command, document, std::move(added), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), raw->newSlatScreenId()));
    });
}

// Changes the values of a screen as one step. What is left out stays.
Answer screenSet(const RunContext& context, const EditOptions& options) {
    const std::string command = "slat-screen set";
    if (!anyValue(options)) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --wall, --side, --start, --end, --full-length, --offset, --bottom, "
                            "--top, --full-height, --slat-width, --slat-depth, --gap, --direction and --material.");
    }
    Answer failed;
    SlatScreen probe;
    if (!applyOptions(command, options, probe, failed) || !checkMaterial(command, context, options, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const SlatScreen* current = floor == nullptr ? nullptr : findSlatScreen(*floor, options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no slat screen " + options.id + "."));
        }
        SlatScreen values = *current;
        Answer refused;
        if (!applyOptions(command, options, values, refused) ||
            !runCommand(command, document, std::make_unique<SetSlatScreenCommand>(options.id, values), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), options.id));
    });
}

// Removes a screen.
Answer screenRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "slat-screen remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveSlatScreenCommand>(options.id); },
        [&](const Plan&, const RemoveSlatScreenCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the screens of every floor, or of one floor with --floor.
Answer screenList(const RunContext& context, const ListOptions& options) {
    const std::string command = "slat-screen list";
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
        any = any || !floor.slatScreens.empty();
    }
    const std::vector<BuildProblem> problems = any ? planProblems(document.project()) : std::vector<BuildProblem>{};
    Json screens = Json::array();
    for (const Floor& floor : plan.floors) {
        if (!options.floor.empty() && floor.id != options.floor) {
            continue;
        }
        for (const SlatScreen& screen : floor.slatScreens) {
            screens.push_back(screenEntry(floor, screen, problems));
        }
    }
    Json result = Json::object();
    result["slat_screens"] = std::move(screens);
    return success(command, std::move(result));
}

// Adds the value options that slat-screen add and slat-screen set share.
void addValueOptions(CLI::App& sub, EditOptions& options, bool adding) {
    auto* wall = sub.add_option("--wall", options.wall, "Id of the wall the screen stands before.")->type_name("id");
    if (adding) {
        wall->required();
    }
    sub.add_option("--side", options.side,
                   adding ? "Which face of the wall: left or right, as seen from its first point toward its second. "
                            "Default: right."
                          : "Which face of the wall: left or right.")
        ->type_name("left|right");
    sub.add_option("--start", options.start, "Where the screen starts along the wall, metres. Default: the wall's start.")
        ->type_name("metres");
    sub.add_option("--end", options.end, "Where the screen ends along the wall, metres. Default: the wall's end.")
        ->type_name("metres");
    if (!adding) {
        sub.add_flag("--full-length", options.fullLength, "Run the screen the whole length of the wall.");
        sub.add_flag("--full-height", options.fullHeight, "Run the screen up to the top of the wall.");
    }
    sub.add_option("--offset", options.offset,
                   adding ? "Gap from the wall face to the back of the slats, 0 to 2 metres. Default: 0.1."
                          : "Gap from the wall face to the back of the slats, 0 to 2 metres.")
        ->type_name("metres");
    sub.add_option("--bottom", options.bottom,
                   adding ? "Height of the bottom above the floor, metres. Default: 0." : "Height of the bottom above the floor, metres.")
        ->type_name("metres");
    sub.add_option("--top", options.top,
                   adding ? "Height of the top above the floor, metres. Default: the wall's height."
                          : "Height of the top above the floor, metres.")
        ->type_name("metres");
    sub.add_option("--slat-width", options.slatWidth,
                   adding ? "Width of each slat, 0.01 to 0.5 metres. Default: 0.06." : "Width of each slat, 0.01 to 0.5 metres.")
        ->type_name("metres");
    sub.add_option("--slat-depth", options.slatDepth,
                   adding ? "How far each slat stands out, 0.01 to 0.5 metres. Default: 0.04."
                          : "How far each slat stands out, 0.01 to 0.5 metres.")
        ->type_name("metres");
    sub.add_option("--gap", options.gap,
                   adding ? "Space between slats, 0.005 to 1 metre. Default: 0.04." : "Space between slats, 0.005 to 1 metre.")
        ->type_name("metres");
    sub.add_option("--direction", options.direction,
                   adding ? "vertical or horizontal. Default: vertical." : "vertical or horizontal.")
        ->type_name("vertical|horizontal");
    sub.add_option("--material", options.material, "Material id, or none for the project's deck default.")->type_name("id");
}

}

std::vector<CommandSpec> slatScreenCommands() {
    CommandSpec add;
    add.words = {"slat-screen", "add"};
    add.description = "Add a screen of slats standing in front of a wall, for example vertical timber battens beside "
                      "a window or a glass balcony. It stands clear of the wall and never cuts its openings.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        addValueOptions(sub, *options, true);
        return [options](const RunContext& context) { return screenAdd(context, *options); };
    };

    CommandSpec set;
    set.words = {"slat-screen", "set"};
    set.description = "Change the wall, range, heights, slats or material of a slat screen.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the slat screen.")->type_name("id")->required();
        addValueOptions(sub, *options, false);
        return [options](const RunContext& context) { return screenSet(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"slat-screen", "remove"};
    remove.description = "Remove a slat screen.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the slat screen.")->type_name("id")->required();
        return [options](const RunContext& context) { return screenRemove(context, *options); };
    };

    CommandSpec list;
    list.words = {"slat-screen", "list"};
    list.description = "List the slat screens with their values, slat counts and the problems the build would report.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Only the screens of this floor.")->type_name("id");
        return [options](const RunContext& context) { return screenList(context, *options); };
    };

    return {add, set, remove, list};
}

}

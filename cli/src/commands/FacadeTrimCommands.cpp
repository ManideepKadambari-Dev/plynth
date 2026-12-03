#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/FacadeTrim.h>
#include <plynth/core/TrimProfiles.h>
#include <plynth/core/commands/BandCommands.h>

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
    std::string kind;
    std::string profile;
    std::optional<double> height;
    bool wallTop = false;
    std::optional<double> profileHeight;
    std::optional<double> profileDepth;
    std::vector<std::string> walls;
    bool allWalls = false;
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

// The band entry: its values and the build problems about it.
Json bandEntry(const Floor& floor, const FacadeBand& band, const std::vector<BuildProblem>& problems) {
    Json entry = Json::object();
    entry["id"] = band.id;
    entry["floor"] = floor.id;
    entry["kind"] = std::string(bandKindName(band.kind));
    entry["profile"] = band.profile;
    entry["height"] = optionalNumber(band.height);
    entry["profile_height"] = band.profileHeight;
    entry["profile_depth"] = band.profileDepth;
    Json walls = Json::array();
    for (const Id& wall : band.walls) {
        walls.push_back(wall);
    }
    entry["walls"] = std::move(walls);
    entry["material"] = band.material ? Json(*band.material) : Json(nullptr);
    Json list = Json::array();
    for (const BuildProblem& problem : problems) {
        if (problem.object != band.id) {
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

// The band entry for an id, read from the changed project.
Json entryFor(const Project& project, const Id& id) {
    const Floor* floor = findFloorContaining(project.plan, id);
    const FacadeBand* band = floor == nullptr ? nullptr : findBand(*floor, id);
    if (band == nullptr) {
        return Json::object();
    }
    return bandEntry(*floor, *band, planProblems(project));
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

// Says whether any value option was given, for band set.
bool anyValue(const EditOptions& options) {
    return !options.kind.empty() || !options.profile.empty() || options.height || options.wallTop ||
           options.profileHeight || options.profileDepth || !options.walls.empty() || options.allWalls ||
           !options.material.empty();
}

// Puts the options that were given into a band. False, with failed filled, for a kind or profile that is not known.
bool applyOptions(const std::string& command, const EditOptions& options, FacadeBand& band, Answer& failed) {
    if (!options.kind.empty()) {
        const std::optional<BandKind> kind = bandKindFromName(options.kind);
        if (!kind) {
            failed = badArguments(command, "bad_arguments", "--kind is band or cornice.");
            return false;
        }
        band.kind = *kind;
    }
    if (!options.profile.empty()) {
        if (findTrimProfile(options.profile) == nullptr) {
            failed = failure(command, fail(ErrorCode::NotFound, "There is no profile " + options.profile +
                                                                    ". Run 'trim profiles' to list them."));
            return false;
        }
        band.profile = options.profile;
    }
    if (options.wallTop) {
        band.height.reset();
    }
    if (options.height) {
        band.height = *options.height;
    }
    if (options.profileHeight) {
        band.profileHeight = *options.profileHeight;
    }
    if (options.profileDepth) {
        band.profileDepth = *options.profileDepth;
    }
    if (options.allWalls) {
        band.walls.clear();
    }
    if (!options.walls.empty()) {
        band.walls = options.walls;
    }
    if (options.material == "none") {
        band.material.reset();
    } else if (!options.material.empty()) {
        band.material = options.material;
    }
    return true;
}

// Adds a band or cornice to a floor. Options left out take the band defaults.
Answer bandAdd(const RunContext& context, const EditOptions& options) {
    const std::string command = "band add";
    FacadeBand band;
    Answer failed;
    if (!applyOptions(command, options, band, failed) || !checkMaterial(command, context, options, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer refused;
        const Floor* floor = resolveFloor(command, document.plan(), options.floor, refused);
        if (floor == nullptr) {
            return refused;
        }
        auto added = std::make_unique<AddBandCommand>(floor->id, band);
        const AddBandCommand* raw = added.get();
        if (!runCommand(command, document, std::move(added), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), raw->newBandId()));
    });
}

// Changes the values of a band as one step. What is left out stays.
Answer bandSet(const RunContext& context, const EditOptions& options) {
    const std::string command = "band set";
    if (!anyValue(options)) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --kind, --profile, --height, --wall-top, --profile-height, "
                            "--profile-depth, --walls, --all-walls and --material.");
    }
    Answer failed;
    FacadeBand probe;
    if (!applyOptions(command, options, probe, failed) || !checkMaterial(command, context, options, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const FacadeBand* current = floor == nullptr ? nullptr : findBand(*floor, options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no band " + options.id + "."));
        }
        FacadeBand values = *current;
        Answer refused;
        if (!applyOptions(command, options, values, refused) ||
            !runCommand(command, document, std::make_unique<SetBandCommand>(options.id, values), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), options.id));
    });
}

// Removes a band or cornice.
Answer bandRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "band remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveBandCommand>(options.id); },
        [&](const Plan&, const RemoveBandCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the bands of every floor, or of one floor with --floor.
Answer bandList(const RunContext& context, const ListOptions& options) {
    const std::string command = "band list";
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
        any = any || !floor.bands.empty();
    }
    const std::vector<BuildProblem> problems = any ? planProblems(document.project()) : std::vector<BuildProblem>{};
    Json bands = Json::array();
    for (const Floor& floor : plan.floors) {
        if (!options.floor.empty() && floor.id != options.floor) {
            continue;
        }
        for (const FacadeBand& band : floor.bands) {
            bands.push_back(bandEntry(floor, band, problems));
        }
    }
    Json result = Json::object();
    result["bands"] = std::move(bands);
    return success(command, std::move(result));
}

// Adds the value options that band add and band set share.
void addValueOptions(CLI::App& sub, EditOptions& options, bool adding) {
    sub.add_option("--kind", options.kind,
                   adding ? "band: a string course at --height. cornice: a moulding at the top of the walls. Default: band."
                          : "band or cornice.")
        ->type_name("band|cornice");
    sub.add_option("--profile", options.profile,
                   "The trim profile of the moulding. Run 'trim profiles' to list them. Default: square, the plain "
                   "rectangle. bevel is a chamfer; string_course and cornice are classic mouldings.")
        ->type_name("id");
    sub.add_option("--height", options.height,
                   "Height of the bottom of a band above the floor, metres. Default: half the ceiling height. A cornice "
                   "ends at the top of the walls unless this is given.")
        ->type_name("metres");
    if (!adding) {
        sub.add_flag("--wall-top", options.wallTop, "Clear --height: a cornice ends at the top of the walls again.");
    }
    sub.add_option("--profile-height", options.profileHeight,
                   adding ? "How tall the moulding is, 0.02 to 2 metres. Default: 0.2." : "How tall the moulding is, 0.02 to 2 metres.")
        ->type_name("metres");
    sub.add_option("--profile-depth", options.profileDepth,
                   adding ? "How far the moulding stands out from the wall, 0.01 to 1.5 metres. Default: 0.1."
                          : "How far the moulding stands out from the wall, 0.01 to 1.5 metres.")
        ->type_name("metres");
    sub.add_option("--walls", options.walls,
                   "The walls the moulding runs along, as ids separated by commas. Default: every outside face of the floor.")
        ->type_name("id,id")
        ->delimiter(',');
    if (!adding) {
        sub.add_flag("--all-walls", options.allWalls, "Run along every outside face of the floor again.");
    }
    sub.add_option("--material", options.material, "Material id, or none for the project's wall default.")->type_name("id");
}

}

std::vector<CommandSpec> facadeTrimCommands() {
    CommandSpec add;
    add.words = {"band", "add"};
    add.description = "Add a band, string course or cornice along the outside walls of a floor. It is broken at "
                      "openings in its height, mitred at corners and follows curved walls.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Id of the floor. Default: the first floor.")->type_name("id");
        addValueOptions(sub, *options, true);
        addLibraryOption(sub, options->library);
        return [options](const RunContext& context) { return bandAdd(context, *options); };
    };

    CommandSpec set;
    set.words = {"band", "set"};
    set.description = "Change the kind, profile, height, size, walls or material of a band.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the band.")->type_name("id")->required();
        addValueOptions(sub, *options, false);
        addLibraryOption(sub, options->library);
        return [options](const RunContext& context) { return bandSet(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"band", "remove"};
    remove.description = "Remove a band or cornice.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the band.")->type_name("id")->required();
        return [options](const RunContext& context) { return bandRemove(context, *options); };
    };

    CommandSpec list;
    list.words = {"band", "list"};
    list.description = "List the bands and cornices with their values and the problems the build would report.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Only the bands of this floor.")->type_name("id");
        return [options](const RunContext& context) { return bandList(context, *options); };
    };

    return {add, set, remove, list};
}

}

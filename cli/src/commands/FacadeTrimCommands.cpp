#include "../CatalogCommon.h"
#include "../Common.h"
#include "../PartAssetCommon.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/FacadeTrim.h>
#include <plynth/core/TrimProfiles.h>
#include <plynth/core/commands/BandCommands.h>
#include <plynth/core/commands/FrameCommands.h>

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
    std::string asset;    // a catalog asset id, or none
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
    entry["asset"] = partAssetJson(band.asset);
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
           !options.material.empty() || !options.asset.empty();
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
    PartAssetChoice asset;
    if (!applyOptions(command, options, band, failed) || !checkMaterial(command, context, options, failed) ||
        !choosePartAsset(command, context, options.library, "--asset", options.asset, asset, failed)) {
        return failed;
    }
    putPartAsset(band.asset, asset);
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
                            "--profile-depth, --walls, --all-walls, --material and --asset.");
    }
    Answer failed;
    FacadeBand probe;
    PartAssetChoice asset;
    if (!applyOptions(command, options, probe, failed) || !checkMaterial(command, context, options, failed) ||
        !choosePartAsset(command, context, options.library, "--asset", options.asset, asset, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const FacadeBand* current = floor == nullptr ? nullptr : findBand(*floor, options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no band " + options.id + "."));
        }
        FacadeBand values = *current;
        putPartAsset(values.asset, asset);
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

struct FrameOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string wall;
    std::optional<double> start;
    std::optional<double> end;
    std::string side;
    std::string fromFloor;
    std::string toFloor;
    std::optional<double> depth;
    std::optional<double> thickness;
    std::string top;
    std::string bottom;
    std::string material; // an id, or none
    std::string asset;    // a catalog asset id, or none
};

// The frame entry: its values and the build problems about it.
Json frameEntry(const FacadeFrame& frame, const std::vector<BuildProblem>& problems) {
    Json entry = Json::object();
    entry["id"] = frame.id;
    entry["wall"] = frame.wall;
    entry["start"] = frame.start;
    entry["end"] = frame.end;
    entry["side"] = frame.side ? Json(std::string(wallSideName(*frame.side))) : Json(nullptr);
    entry["from_floor"] = frame.fromFloor;
    entry["to_floor"] = frame.toFloor;
    entry["depth"] = frame.depth;
    entry["thickness"] = frame.thickness;
    entry["top"] = frame.top;
    entry["asset"] = partAssetJson(frame.asset);
    entry["bottom"] = frame.bottom;
    entry["material"] = frame.material ? Json(*frame.material) : Json(nullptr);
    Json list = Json::array();
    for (const BuildProblem& problem : problems) {
        if (problem.object != frame.id) {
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

// The frame entry for an id, read from the changed project.
Json frameEntryFor(const Project& project, const Id& id) {
    const FacadeFrame* frame = findFrame(project.plan, id);
    return frame == nullptr ? Json::object() : frameEntry(*frame, planProblems(project));
}

// Says whether any value option was given, for frame set.
bool anyFrameValue(const FrameOptions& o) {
    return !o.wall.empty() || o.start || o.end || !o.side.empty() || !o.fromFloor.empty() || !o.toFloor.empty() ||
           o.depth || o.thickness || !o.top.empty() || !o.bottom.empty() || !o.material.empty() || !o.asset.empty();
}

// Puts the options that were given into a frame.
bool applyFrameOptions(const std::string& command, const FrameOptions& o, FacadeFrame& frame, Answer& failed) {
    if (!o.wall.empty()) {
        frame.wall = o.wall;
    }
    if (o.start) {
        frame.start = *o.start;
    }
    if (o.end) {
        frame.end = *o.end;
    }
    if (!o.side.empty()) {
        if (o.side == "auto") {
            frame.side.reset();
        } else {
            const std::optional<WallSide> side = wallSideFromName(o.side);
            if (!side) {
                failed = badArguments(command, "bad_arguments", "--side is left, right or auto.");
                return false;
            }
            frame.side = *side;
        }
    }
    if (!o.fromFloor.empty()) {
        frame.fromFloor = o.fromFloor;
    }
    if (!o.toFloor.empty()) {
        frame.toFloor = o.toFloor;
    }
    if (o.depth) {
        frame.depth = *o.depth;
    }
    if (o.thickness) {
        frame.thickness = *o.thickness;
    }
    if (!o.top.empty()) {
        frame.top = o.top == "on";
    }
    if (!o.bottom.empty()) {
        frame.bottom = o.bottom == "on";
    }
    if (o.material == "none") {
        frame.material.reset();
    } else if (!o.material.empty()) {
        if (!checkIdArgument(command, o.material, failed)) {
            return false;
        }
        frame.material = o.material;
    }
    return true;
}

// Adds a frame on a span of a wall. The floors default to the wall's own floor.
Answer frameAdd(const RunContext& context, const FrameOptions& options) {
    const std::string command = "frame add";
    FacadeFrame frame;
    Answer failed;
    PartAssetChoice asset;
    if (!applyFrameOptions(command, options, frame, failed) ||
        !choosePartAsset(command, context, options.library, "--asset", options.asset, asset, failed)) {
        return failed;
    }
    putPartAsset(frame.asset, asset);
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), frame.wall);
        if (frame.fromFloor.empty()) {
            if (floor == nullptr) {
                return failure(command, fail(ErrorCode::NotFound, "There is no wall " + frame.wall + "."));
            }
            frame.fromFloor = floor->id;
        }
        if (frame.toFloor.empty()) {
            frame.toFloor = frame.fromFloor;
        }
        auto added = std::make_unique<AddFrameCommand>(frame);
        const AddFrameCommand* raw = added.get();
        Answer refused;
        if (!runCommand(command, document, std::move(added), refused)) {
            return refused;
        }
        return success(command, frameEntryFor(document.project(), raw->newFrameId()));
    });
}

// Changes the values of a frame as one step. What is left out stays.
Answer frameSet(const RunContext& context, const FrameOptions& options) {
    const std::string command = "frame set";
    if (!anyFrameValue(options)) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --wall, --start, --end, --side, --from-floor, --to-floor, --depth, "
                            "--thickness, --top, --bottom, --material and --asset.");
    }
    PartAssetChoice asset;
    Answer failed;
    if (!choosePartAsset(command, context, options.library, "--asset", options.asset, asset, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const FacadeFrame* current = findFrame(document.plan(), options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no frame " + options.id + "."));
        }
        FacadeFrame values = *current;
        putPartAsset(values.asset, asset);
        Answer refused;
        if (!applyFrameOptions(command, options, values, refused) ||
            !runCommand(command, document, std::make_unique<SetFrameCommand>(options.id, values), refused)) {
            return refused;
        }
        return success(command, frameEntryFor(document.project(), options.id));
    });
}

// Removes a frame.
Answer frameRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "frame remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveFrameCommand>(options.id); },
        [&](const Plan&, const RemoveFrameCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the frames of the plan.
Answer frameList(const RunContext& context, const RemoveOptions& options) {
    const std::string command = "frame list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Plan& plan = document.plan();
    const std::vector<BuildProblem> problems =
        plan.frames.empty() ? std::vector<BuildProblem>{} : planProblems(document.project());
    Json frames = Json::array();
    for (const FacadeFrame& frame : plan.frames) {
        frames.push_back(frameEntry(frame, problems));
    }
    Json result = Json::object();
    result["frames"] = std::move(frames);
    return success(command, std::move(result));
}

// Adds the value options that frame add and frame set share.
void addFrameValueOptions(CLI::App& sub, FrameOptions& o, bool adding) {
    auto* wall = sub.add_option("--wall", o.wall, "Id of the wall that gives the face and the span. It is on the lowest floor of the frame.")
                     ->type_name("id");
    if (adding) {
        wall->required();
    }
    sub.add_option("--start", o.start, adding ? "Where the frame starts along the wall, metres. Default: 0." : "Where the frame starts along the wall, metres.")
        ->type_name("metres");
    sub.add_option("--end", o.end, adding ? "Where the frame ends along the wall, metres. Default: 1." : "Where the frame ends along the wall, metres.")
        ->type_name("metres");
    sub.add_option("--side", o.side,
                   "The wall face, left or right as seen from the wall's first point toward its second, or auto for the "
                   "face that looks into no room. Default: auto.")
        ->type_name("left|right|auto");
    sub.add_option("--from-floor", o.fromFloor, "The lowest floor of the frame. Default: the floor of the wall.")->type_name("id");
    sub.add_option("--to-floor", o.toFloor, "The highest floor of the frame. Default: the lowest floor.")->type_name("id");
    sub.add_option("--depth", o.depth,
                   adding ? "How far the frame stands out from the wall face, 0.01 to 3 metres. Default: 0.6."
                          : "How far the frame stands out from the wall face, 0.01 to 3 metres.")
        ->type_name("metres");
    sub.add_option("--thickness", o.thickness,
                   adding ? "The width of each side seen from the front, 0.02 to 2 metres. Default: 0.3."
                          : "The width of each side seen from the front, 0.02 to 2 metres.")
        ->type_name("metres");
    sub.add_option("--top", o.top, "Whether the frame has a top side. Default: on.")
        ->type_name("on|off")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--bottom", o.bottom, "Whether the frame has a bottom side. Default: on.")
        ->type_name("on|off")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--material", o.material, "Material id, or none for the project's wall default.")->type_name("id");
    addPartAssetOption(sub, "--asset", o.asset, "the whole frame");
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
    addPartAssetOption(sub, "--asset", options.asset, "the band, repeated along every straight piece");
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

std::vector<CommandSpec> frameCommands() {
    CommandSpec add;
    add.words = {"frame", "add"};
    add.description = "Add a projecting frame: a deep open box standing out from a span of a wall over one or more floors, "
                      "as round a balcony or a window group. It joins the slabs it passes.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<FrameOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        addFrameValueOptions(sub, *options, true);
        return [options](const RunContext& context) { return frameAdd(context, *options); };
    };

    CommandSpec set;
    set.words = {"frame", "set"};
    set.description = "Change the wall, span, floors, depth, sides or material of a frame.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<FrameOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the frame.")->type_name("id")->required();
        addFrameValueOptions(sub, *options, false);
        return [options](const RunContext& context) { return frameSet(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"frame", "remove"};
    remove.description = "Remove a frame.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the frame.")->type_name("id")->required();
        return [options](const RunContext& context) { return frameRemove(context, *options); };
    };

    CommandSpec list;
    list.words = {"frame", "list"};
    list.description = "List the frames with their values and the problems the build would report.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        return [options](const RunContext& context) { return frameList(context, *options); };
    };

    return {add, set, remove, list};
}

}

#include "../CatalogCommon.h"
#include "../Common.h"
#include "../PartAssetCommon.h"

#include <plynth/core/Decals.h>
#include <plynth/core/DoubleHeight.h>
#include <plynth/core/JaliPatterns.h>
#include <plynth/core/PlanShapes.h>
#include <plynth/core/Shells.h>
#include <plynth/core/SplitLevels.h>
#include <plynth/core/catalog/MaterialCatalog.h>
#include <plynth/core/commands/ShapeCommands.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <exception>
#include <memory>
#include <numbers>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

constexpr double kFullTurn = 360.0;

struct RoomLevelOptions {
    std::string project;
    std::string id;
    std::optional<double> offset;
};

struct RoomCeilingOptions {
    std::string project;
    std::string id;
    std::string height; // metres, or none
};

struct GalleryOptions {
    std::string project;
    std::string id;
    std::string railing; // on or off
    std::string style;   // a railing style, or none
};

struct StepsOptions {
    std::string project;
    std::string floor;
    std::string atDoors; // on or off
};

struct LeanOptions {
    std::string project;
    std::string id;
    std::optional<double> lean;
    std::optional<double> batter;
    bool off = false;
};

struct JaliOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string pattern;
    std::string image;
    std::optional<double> thickness;
    std::optional<double> depth;
    std::string asset; // a catalog asset id, or none
    bool off = false;
};

struct DecalOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string floor;
    std::string decal;
    std::string surface;
    std::string wall;
    std::string side;
    std::optional<double> x;
    std::optional<double> y;
    std::optional<double> z;
    std::optional<double> width;
    std::optional<double> height;
    std::optional<double> rotation;
    std::string asset; // a catalog asset id, or none
};

struct ShellOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string floor;
    std::string type;
    std::vector<std::string> outline;
    std::string circle; // x,y,radius
    int segments = 32;
    std::optional<double> rise;
    std::optional<double> thickness;
    std::string material;             // an id, or none
    std::vector<std::string> doors;   // angle,width,height
    std::vector<std::string> windows; // angle,width,height,sill
    bool noOpenings = false;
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
    return !numbers.empty();
}

// Puts a number of degrees into the range from 0 up to 360.
double wrapDegrees(double degrees) {
    double wrapped = std::fmod(degrees, kFullTurn);
    if (wrapped < 0.0) {
        wrapped += kFullTurn;
    }
    return wrapped;
}

// Text for an optional value: the value, or null.
Json textOrNull(const std::optional<std::string>& text) {
    return text ? Json(*text) : Json(nullptr);
}

// The room entry with its level offset.
Json levelEntry(const Plan& plan, const Id& id) {
    const Floor* floor = findFloorContaining(plan, id);
    const Room* room = floor == nullptr ? nullptr : findRoom(*floor, id);
    if (room == nullptr) {
        return Json::object();
    }
    Json entry = roomEntry(*floor, *room);
    entry["level_offset"] = room->levelOffset;
    return entry;
}

// The wall entry with its lean and batter.
Json leanEntry(const Plan& plan, const Id& id) {
    const Floor* floor = findFloorContaining(plan, id);
    const Wall* wall = floor == nullptr ? nullptr : findWall(*floor, id);
    if (wall == nullptr) {
        return Json::object();
    }
    Json entry = wallEntry(*floor, *wall);
    entry["lean"] = wall->lean;
    entry["batter"] = wall->batter;
    return entry;
}

// The opening entry, with "jali" null when it has no pattern.
Json jaliEntry(const Plan& plan, const Id& id) {
    const Floor* floor = findFloorContaining(plan, id);
    const Opening* opening = floor == nullptr ? nullptr : findOpening(*floor, id);
    if (opening == nullptr) {
        return Json::object();
    }
    Json entry = openingEntry(*floor, *opening);
    if (!opening->jali) {
        entry["jali"] = nullptr;
    }
    return entry;
}

// The decal entry.
Json decalEntry(const Floor& floor, const Decal& decal) {
    Json entry = Json::object();
    entry["id"] = decal.id;
    entry["floor"] = floor.id;
    entry["decal"] = decal.decal;
    entry["surface"] = std::string(decalSurfaceName(decal.surface));
    entry["wall"] = textOrNull(decal.wall);
    entry["side"] = decal.side ? Json(std::string(wallSideName(*decal.side))) : Json(nullptr);
    entry["x"] = decal.x;
    entry["y"] = decal.y;
    entry["z"] = decal.z;
    entry["width"] = decal.width;
    entry["height"] = decal.height;
    entry["rotation"] = decal.rotation;
    entry["asset"] = partAssetJson(decal.asset);
    return entry;
}

// The decal entry for an id, read from the changed plan.
Json decalEntryFor(const Plan& plan, const Id& id) {
    const Floor* floor = findFloorContaining(plan, id);
    const Decal* found = floor == nullptr ? nullptr : findDecal(*floor, id);
    return found == nullptr ? Json::object() : decalEntry(*floor, *found);
}

// The shell entry.
Json shellEntry(const Floor& floor, const Shell& shell) {
    Json entry = Json::object();
    entry["id"] = shell.id;
    entry["floor"] = floor.id;
    entry["type"] = shell.type;
    Json outline = Json::array();
    for (const PlanXY& point : shell.outline) {
        Json pair = Json::array();
        pair.push_back(point.x);
        pair.push_back(point.y);
        outline.push_back(std::move(pair));
    }
    entry["outline"] = std::move(outline);
    entry["rise"] = shell.rise;
    entry["thickness"] = shell.thickness;
    entry["material"] = textOrNull(shell.material);
    Json openings = Json::array();
    for (const ShellOpening& o : shell.openings) {
        Json jo = Json::object();
        jo["id"] = o.id;
        jo["type"] = std::string(openingTypeName(o.type));
        jo["shape"] = o.shape;
        jo["angle"] = o.angle;
        jo["width"] = o.width;
        jo["height"] = o.height;
        jo["sill"] = o.sill;
        openings.push_back(std::move(jo));
    }
    entry["openings"] = std::move(openings);
    const ShellCheck check = checkShellBuild(shell, floor.id);
    if (!check.problems.empty()) {
        Json problems = Json::array();
        for (const BuildProblem& problem : check.problems) {
            Json one = Json::object();
            one["code"] = problem.code;
            one["severity"] = std::string(buildSeverityName(problem.severity));
            one["message"] = problem.message;
            one["object"] = problem.object;
            problems.push_back(std::move(one));
        }
        entry["problems"] = std::move(problems);
    }
    return entry;
}

// The shell entry for an id, read from the changed plan.
Json shellEntryFor(const Plan& plan, const Id& id) {
    const Floor* floor = findFloorContaining(plan, id);
    const Shell* found = floor == nullptr ? nullptr : findShell(*floor, id);
    return found == nullptr ? Json::object() : shellEntry(*floor, *found);
}

// Checks a material id of an option against the library. Nothing to check for none or empty.
bool checkMaterial(const std::string& command, const RunContext& context, const std::string& library,
                   const std::string& id, Answer& failed) {
    if (id.empty() || id == "none") {
        return true;
    }
    if (!checkIdArgument(command, id, failed)) {
        return false;
    }
    OpenedMaterialCatalog opened;
    if (!openMaterialCatalog(command, context, library, opened, failed)) {
        return false;
    }
    const MaterialForUse usable = materialForUse(*opened.catalog, id);
    if (!usable.status.ok()) {
        failed = failure(command, usable.status);
        return false;
    }
    return true;
}

// Room level: the offset of a room's floor from its floor's level, in metres.
Answer roomLevel(const RunContext& context, const RoomLevelOptions& options) {
    const std::string command = "room level";
    if (!options.offset) {
        return badArguments(command, "bad_arguments",
                            "Give --offset in metres, above the floor's level or below it as a negative number. 0 puts the room "
                            "back at the floor's level.");
    }
    return edit(
        command, context, options.project,
        [&](const Plan&) { return std::make_unique<SetRoomLevelCommand>(options.id, *options.offset); },
        [&](const Plan& plan, const SetRoomLevelCommand&) { return levelEntry(plan, options.id); });
}

Json galleryEntry(const Plan& plan, const Id& id);

// Room ceiling: the room's own ceiling height, or none for its floor's.
Answer roomCeiling(const RunContext& context, const RoomCeilingOptions& options) {
    const std::string command = "room ceiling";
    std::optional<double> height;
    if (options.height.empty()) {
        return badArguments(command, "bad_arguments", "Give --height in metres, or none for the floor's ceiling height.");
    }
    if (options.height != "none") {
        std::vector<double> n;
        if (!parseNumbers(options.height, n) || n.size() != 1) {
            return badArguments(command, "bad_arguments", "--height is a number of metres, or none.");
        }
        height = n[0];
    }
    return edit(
        command, context, options.project,
        [&](const Plan&) { return std::make_unique<SetRoomCeilingCommand>(options.id, height); },
        [&](const Plan& plan, const SetRoomCeilingCommand&) { return galleryEntry(plan, options.id); });
}

// What the build makes of a double height room: whether the room is one, its built ceiling, the floor that is cut and
// the walls that rise to the ceiling. Only "double_height": false for a room that is not.
Json doubleHeightEntry(const Plan& plan, const Id& roomId) {
    Json entry = Json::object();
    for (const DoubleHeightRoom& d : doubleHeightRooms(plan)) {
        if (d.room != roomId) {
            continue;
        }
        entry["double_height"] = true;
        entry["ceiling"] = d.ceiling;
        entry["storey"] = d.storey;
        entry["upper_floor"] = d.upperFloor;
        entry["gallery_railing"] = d.opening.railing;
        entry["gallery_railing_style"] = d.opening.railingStyle;
        entry["raised_walls"] = d.raisedWalls;
        return entry;
    }
    entry["double_height"] = false;
    return entry;
}

// The room entry with its levels, ceiling and double height values.
Json galleryEntry(const Plan& plan, const Id& id) {
    Json entry = levelEntry(plan, id);
    const Floor* floor = findFloorContaining(plan, id);
    const Room* room = floor == nullptr ? nullptr : findRoom(*floor, id);
    if (room == nullptr) {
        return entry;
    }
    entry["ceiling_height"] = room->ceilingHeight ? Json(*room->ceilingHeight) : Json(nullptr);
    entry["gallery_railing"] = room->galleryRailing;
    entry["gallery_railing_style"] = textOrNull(room->galleryRailingStyle);
    const Json built = doubleHeightEntry(plan, id);
    for (const auto& [key, value] : built.items()) {
        if (key == "gallery_railing" || key == "gallery_railing_style") {
            continue;
        }
        entry[key] = value;
    }
    return entry;
}

// Room gallery: the guard rail round the opening a double height room makes in the floor above.
Answer roomGallery(const RunContext& context, const GalleryOptions& options) {
    const std::string command = "room gallery";
    if (options.railing.empty() && options.style.empty()) {
        return badArguments(command, "bad_arguments",
                            "Give --railing on or off, --style with a railing style, or both. A room is double height when "
                            "its ceiling is above its floor's ceiling height ('room ceiling').");
    }
    return edit(
        command, context, options.project,
        [&](const Plan& plan) {
            const Floor* floor = findFloorContaining(plan, options.id);
            const Room* room = floor == nullptr ? nullptr : findRoom(*floor, options.id);
            bool railing = room == nullptr ? true : room->galleryRailing;
            std::optional<std::string> style = room == nullptr ? std::nullopt : room->galleryRailingStyle;
            if (!options.railing.empty()) {
                railing = options.railing == "on";
            }
            if (!options.style.empty()) {
                style = options.style == "none" ? std::nullopt : std::optional<std::string>(options.style);
            }
            return std::make_unique<SetRoomGalleryCommand>(options.id, railing, style);
        },
        [&](const Plan& plan, const SetRoomGalleryCommand&) { return galleryEntry(plan, options.id); });
}

// Room double-height: the double height rooms of every floor, or of one floor with --floor, as the build makes them.
Answer roomDoubleHeight(const RunContext& context, const ListOptions& options) {
    const std::string command = "room double-height";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Plan& plan = document.plan();
    if (!options.floor.empty() && findFloor(plan, options.floor) == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no floor " + options.floor + "."));
    }
    Json rooms = Json::array();
    for (const DoubleHeightRoom& d : doubleHeightRooms(plan)) {
        if (!options.floor.empty() && d.floor != options.floor) {
            continue;
        }
        Json entry = Json::object();
        entry["room"] = d.room;
        entry["floor"] = d.floor;
        entry["upper_floor"] = d.upperFloor;
        entry["ceiling"] = d.ceiling;
        entry["storey"] = d.storey;
        entry["gallery_railing"] = d.opening.railing;
        entry["gallery_railing_style"] = d.opening.railingStyle;
        entry["raised_walls"] = d.raisedWalls;
        rooms.push_back(std::move(entry));
    }
    Json problems = Json::array();
    for (const BuildProblem& problem : doubleHeightProblems(plan)) {
        if (!options.floor.empty() && problem.floor != options.floor) {
            continue;
        }
        Json item = Json::object();
        item["code"] = problem.code;
        item["floor"] = problem.floor;
        item["object"] = problem.object;
        item["message"] = problem.message;
        problems.push_back(std::move(item));
    }
    Json result = Json::object();
    result["rooms"] = std::move(rooms);
    result["problems"] = std::move(problems);
    return success(command, std::move(result));
}

// Floor steps: whether doors between rooms at different levels get steps.
Answer floorSteps(const RunContext& context, const StepsOptions& options) {
    const std::string command = "floor steps";
    if (options.atDoors.empty()) {
        return badArguments(command, "bad_arguments", "Give --at-doors on or off.");
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer refused;
        const Floor* floor = resolveFloor(command, document.plan(), options.floor, refused);
        if (floor == nullptr) {
            return refused;
        }
        const Id floorId = floor->id;
        const bool on = options.atDoors == "on";
        if (!runCommand(command, document, std::make_unique<SetFloorStepsAtDoorsCommand>(floorId, on), refused)) {
            return refused;
        }
        Json result = Json::object();
        result["floor"] = floorId;
        result["steps_at_doors"] = on;
        return success(command, std::move(result));
    });
}

// Wall lean: the sideways lean and the batter of a wall. What is left out stays.
Answer wallLean(const RunContext& context, const LeanOptions& options) {
    const std::string command = "wall lean";
    if (options.off && (options.lean || options.batter)) {
        return badArguments(command, "bad_arguments", "Give --off alone, or --lean and --batter, not both.");
    }
    if (!options.off && !options.lean && !options.batter) {
        return badArguments(command, "bad_arguments", "Give --lean, --batter or --off.");
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const Wall* wall = floor == nullptr ? nullptr : findWall(*floor, options.id);
        if (wall == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no wall " + options.id + "."));
        }
        const double lean = options.off ? 0.0 : options.lean.value_or(wall->lean);
        const double batter = options.off ? 0.0 : options.batter.value_or(wall->batter);
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetWallLeanCommand>(options.id, lean, batter), refused)) {
            return refused;
        }
        return success(command, leanEntry(document.plan(), options.id));
    });
}

// Opening jali: puts a jali pattern on an opening, or takes it off.
Answer openingJali(const RunContext& context, const JaliOptions& options) {
    const std::string command = "opening jali";
    const bool anyValue = !options.pattern.empty() || !options.image.empty() || options.thickness || options.depth ||
                          !options.asset.empty();
    if (options.off && anyValue) {
        return badArguments(command, "bad_arguments", "Give --off alone, or the values of the pattern.");
    }
    if (!options.off && !anyValue) {
        return badArguments(command, "bad_arguments", "Give --pattern, --image, --thickness, --depth, --asset or --off.");
    }
    PartAssetChoice asset;
    Answer failed;
    if (!choosePartAsset(command, context, options.library, "--asset", options.asset, asset, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const Opening* opening = floor == nullptr ? nullptr : findOpening(*floor, options.id);
        if (opening == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no opening " + options.id + "."));
        }
        std::optional<JaliFill> values;
        if (!options.off) {
            values = opening->jali.value_or(JaliFill{});
            if (!options.pattern.empty()) {
                values->pattern = options.pattern;
                if (options.pattern != "image" && options.image.empty()) {
                    values->image.reset();
                }
            }
            if (!options.image.empty()) {
                std::string path = options.image;
                std::replace(path.begin(), path.end(), '\\', '/');
                values->image = path;
                if (options.pattern.empty()) {
                    values->pattern = "image";
                }
            }
            if (options.thickness) {
                values->thickness = *options.thickness;
                if (!options.depth) {
                    values->depth = std::min(values->depth, values->thickness);
                }
            }
            if (options.depth) {
                values->depth = *options.depth;
            }
            putPartAsset(values->asset, asset);
            if (const Status known = checkJaliPattern(*values); !known.ok()) {
                return failure(command, known);
            }
        }
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetOpeningJaliCommand>(options.id, values), refused)) {
            return refused;
        }
        return success(command, jaliEntry(document.plan(), options.id));
    });
}

// Puts the options that were given into a decal.
bool applyDecalOptions(const std::string& command, const DecalOptions& options, Decal& decal, Answer& failed) {
    if (!options.decal.empty()) {
        decal.decal = options.decal;
    }
    if (!options.surface.empty()) {
        decal.surface = *decalSurfaceFromName(options.surface);
    } else if (!options.wall.empty()) {
        decal.surface = DecalSurface::Wall;
    }
    if (!options.wall.empty()) {
        decal.wall = options.wall;
    }
    if (!options.side.empty()) {
        decal.side = wallSideFromName(options.side);
    }
    if (decal.surface != DecalSurface::Wall) {
        decal.wall.reset();
        decal.side.reset();
        decal.z = 0.0;
    }
    if (options.x) {
        decal.x = *options.x;
    }
    if (options.y) {
        decal.y = *options.y;
    }
    if (options.z) {
        decal.z = *options.z;
    }
    if (options.width) {
        decal.width = *options.width;
    }
    if (options.height) {
        decal.height = *options.height;
    }
    if (options.rotation) {
        if (!std::isfinite(*options.rotation)) {
            failed = badArguments(command, "bad_arguments", "--rotation must be a number of degrees.");
            return false;
        }
        decal.rotation = wrapDegrees(*options.rotation);
    }
    return true;
}

// Adds a decal to a floor.
Answer decalAdd(const RunContext& context, const DecalOptions& options) {
    const std::string command = "decal add";
    if (options.decal.empty()) {
        return badArguments(command, "bad_arguments", "Give the decal with --decal, an id of the decal library.");
    }
    if (options.surface.empty() && options.wall.empty()) {
        return badArguments(command, "bad_arguments", "Give --surface, or --wall and --side for a decal on a wall.");
    }
    if (!options.x || !options.y) {
        return badArguments(command, "bad_arguments", "Give --x and --y, where the centre of the decal is on the plan.");
    }
    PartAssetChoice asset;
    Answer failed;
    if (!choosePartAsset(command, context, options.library, "--asset", options.asset, asset, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer refused;
        const Floor* floor = resolveFloor(command, document.plan(), options.floor, refused);
        if (floor == nullptr) {
            return refused;
        }
        Decal decal;
        if (!applyDecalOptions(command, options, decal, refused)) {
            return refused;
        }
        putPartAsset(decal.asset, asset);
        if (const DecalEntry* entry = findDecalEntry(decal.decal)) {
            if (!options.width) {
                decal.width = entry->defaultWidth();
            }
            if (!options.height) {
                decal.height = entry->defaultHeight();
            }
            if (!options.z && decal.surface == DecalSurface::Wall) {
                decal.z = std::min(1.0, decal.height / 2.0 + 0.05);
            }
        }
        auto added = std::make_unique<AddDecalCommand>(floor->id, decal);
        const AddDecalCommand* raw = added.get();
        if (!runCommand(command, document, std::move(added), refused)) {
            return refused;
        }
        return success(command, decalEntryFor(document.plan(), raw->newDecalId()));
    });
}

// Changes a decal as one step. What is left out stays.
Answer decalSet(const RunContext& context, const DecalOptions& options) {
    const std::string command = "decal set";
    if (options.decal.empty() && options.surface.empty() && options.wall.empty() && options.side.empty() && !options.x &&
        !options.y && !options.z && !options.width && !options.height && !options.rotation && options.asset.empty()) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --decal, --surface, --wall, --side, --x, --y, --z, --width, --height, "
                            "--rotation and --asset.");
    }
    PartAssetChoice asset;
    Answer failed;
    if (!choosePartAsset(command, context, options.library, "--asset", options.asset, asset, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const Decal* current = floor == nullptr ? nullptr : findDecal(*floor, options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no decal " + options.id + "."));
        }
        Decal values = *current;
        Answer refused;
        if (!applyDecalOptions(command, options, values, refused)) {
            return refused;
        }
        putPartAsset(values.asset, asset);
        if (!runCommand(command, document, std::make_unique<SetDecalCommand>(options.id, values), refused)) {
            return refused;
        }
        return success(command, decalEntryFor(document.plan(), options.id));
    });
}

// Removes a decal.
Answer decalRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "decal remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveDecalCommand>(options.id); },
        [&](const Plan&, const RemoveDecalCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the jali patterns that can be used: the registry's and the picture. Needs no project.
Answer jaliPatterns(const RunContext&) {
    Json patterns = Json::array();
    for (const JaliPattern* pattern : allJaliPatterns()) {
        Json entry = Json::object();
        entry["id"] = std::string(pattern->id());
        entry["name"] = std::string(pattern->name());
        entry["description"] = std::string(pattern->description());
        patterns.push_back(std::move(entry));
    }
    Json image = Json::object();
    image["id"] = std::string(kJaliImagePattern);
    image["name"] = "Image";
    image["description"] = "A picture of your own as the mask: white parts are cut out, dark and clear parts stay solid.";
    patterns.push_back(std::move(image));
    Json result = Json::object();
    result["patterns"] = std::move(patterns);
    return success("opening patterns", std::move(result));
}

// Lists the decals of the library: id (also the library material id), name, category, default size and the surfaces.
Answer decalCatalog(const RunContext&) {
    Json decals = Json::array();
    for (const DecalEntry* entry : allDecalEntries()) {
        Json surfaces = Json::array();
        for (const DecalSurface surface : {DecalSurface::Wall, DecalSurface::Floor, DecalSurface::Ceiling}) {
            if (entry->fits(surface)) {
                surfaces.push_back(std::string(decalSurfaceName(surface)));
            }
        }
        Json item = Json::object();
        item["id"] = std::string(entry->id());
        item["name"] = std::string(entry->name());
        item["category"] = std::string(entry->category());
        item["width"] = entry->defaultWidth();
        item["height"] = entry->defaultHeight();
        item["surfaces"] = std::move(surfaces);
        decals.push_back(std::move(item));
    }
    Json result = Json::object();
    result["decals"] = std::move(decals);
    return success("decal catalog", std::move(result));
}

// Lists the rules that place decals by where they belong.
Answer decalRules(const RunContext&) {
    Json rules = Json::array();
    for (const DecalRule* rule : allDecalRules()) {
        Json item = Json::object();
        item["id"] = std::string(rule->id());
        item["name"] = std::string(rule->name());
        item["description"] = std::string(rule->description());
        item["decal"] = std::string(rule->defaultDecal());
        rules.push_back(std::move(item));
    }
    Json result = Json::object();
    result["rules"] = std::move(rules);
    return success("decal rules", std::move(result));
}

struct PlaceOptions {
    std::string project;
    std::string floor;
    std::string rule;
    std::string decal;
    int seed = 1;
};

// Lays decals on a floor by a rule, one decal after another, and answers with the decals added.
Answer decalPlace(const RunContext& context, const PlaceOptions& options) {
    const std::string command = "decal place";
    const DecalRule* rule = findDecalRule(options.rule);
    if (rule == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no decal rule " + options.rule + ". decal rules lists them."));
    }
    const std::string wanted = options.decal.empty() ? std::string(rule->defaultDecal()) : options.decal;
    const DecalEntry* entry = findDecalEntry(wanted);
    if (entry == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no decal " + wanted + " in the decal library. decal catalog lists them."));
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer refused;
        const Floor* floor = resolveFloor(command, document.plan(), options.floor, refused);
        if (floor == nullptr) {
            return refused;
        }
        auto place = std::make_unique<PlaceDecalsCommand>(floor->id, options.rule, wanted, static_cast<unsigned>(options.seed));
        const PlaceDecalsCommand* raw = place.get();
        if (!runCommand(command, document, std::move(place), refused)) {
            return refused;
        }
        Json added = Json::array();
        for (const Id& id : raw->addedIds()) {
            added.push_back(decalEntryFor(document.plan(), id));
        }
        const std::size_t count = raw->addedIds().size();
        Json result = Json::object();
        result["rule"] = options.rule;
        result["added"] = static_cast<int>(count);
        result["decals"] = std::move(added);
        return success(command, std::move(result));
    });
}

// Lists the decals of every floor, or of one floor with --floor.
Answer decalList(const RunContext& context, const ListOptions& options) {
    const std::string command = "decal list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Plan& plan = document.plan();
    if (!options.floor.empty() && findFloor(plan, options.floor) == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no floor " + options.floor + "."));
    }
    Json decals = Json::array();
    for (const Floor& floor : plan.floors) {
        if (!options.floor.empty() && floor.id != options.floor) {
            continue;
        }
        for (const Decal& decal : floor.decals) {
            decals.push_back(decalEntry(floor, decal));
        }
    }
    Json result = Json::object();
    result["decals"] = std::move(decals);
    return success(command, std::move(result));
}

// Reads the --outline and --circle options into an outline. False, with failed filled, for values that cannot be read.
bool readShellOutline(const std::string& command, const ShellOptions& options, std::optional<std::vector<PlanXY>>& outline,
                      Answer& failed) {
    if (!options.outline.empty() && !options.circle.empty()) {
        failed = badArguments(command, "bad_arguments", "Give --circle or --outline, not both.");
        return false;
    }
    if (!options.circle.empty()) {
        std::vector<double> n;
        if (!parseNumbers(options.circle, n) || n.size() != 3 || !(n[2] > 0.0)) {
            failed = badArguments(command, "bad_arguments",
                                  "--circle is three numbers in metres: x,y,radius, with a radius above 0.");
            return false;
        }
        if (options.segments < 8 || options.segments > 128) {
            failed = badArguments(command, "bad_arguments", "--segments is a whole number from 8 to 128.");
            return false;
        }
        std::vector<PlanXY> points;
        for (int i = 0; i < options.segments; ++i) {
            const double angle = 2.0 * std::numbers::pi * i / options.segments;
            points.push_back({n[0] + n[2] * std::cos(angle), n[1] + n[2] * std::sin(angle)});
        }
        outline = std::move(points);
    } else if (!options.outline.empty()) {
        std::vector<PlanXY> points;
        for (const std::string& value : options.outline) {
            std::istringstream words(value);
            std::string word;
            while (words >> word) {
                std::vector<double> pair;
                if (!parseNumbers(word, pair) || pair.size() != 2) {
                    failed = badArguments(command, "bad_arguments",
                                          "Each point of --outline must be two numbers in metres, as x,y.");
                    return false;
                }
                points.push_back({pair[0], pair[1]});
            }
        }
        outline = std::move(points);
    }
    return true;
}

// Reads the --door and --window options into openings, as the whole new list. False, with failed filled, for bad values.
bool readShellOpenings(const std::string& command, const ShellOptions& options,
                       std::optional<std::vector<ShellOpening>>& openings, Answer& failed) {
    if (options.noOpenings && (!options.doors.empty() || !options.windows.empty())) {
        failed = badArguments(command, "bad_arguments", "Give --no-openings alone, or --door and --window, not both.");
        return false;
    }
    if (options.noOpenings) {
        openings = std::vector<ShellOpening>{};
        return true;
    }
    if (options.doors.empty() && options.windows.empty()) {
        return true;
    }
    std::vector<ShellOpening> made;
    for (const bool door : {true, false}) {
        for (const std::string& text : door ? options.doors : options.windows) {
            std::vector<double> n;
            const std::size_t most = door ? 3 : 4;
            if (!parseNumbers(text, n) || n.size() < 3 || n.size() > most) {
                failed = badArguments(command, "bad_arguments",
                                      door ? "--door is angle,width,height in degrees and metres."
                                           : "--window is angle,width,height,sill in degrees and metres, the sill is optional.");
                return false;
            }
            ShellOpening o;
            o.type = door ? OpeningType::Door : OpeningType::Window;
            o.angle = wrapDegrees(n[0]);
            o.width = n[1];
            o.height = n[2];
            o.sill = n.size() > 3 ? n[3] : (door ? 0.0 : 0.9);
            made.push_back(std::move(o));
        }
    }
    openings = std::move(made);
    return true;
}

// Puts the options that were given into a shell.
void applyShellOptions(const ShellOptions& options, const std::optional<std::vector<PlanXY>>& outline,
                       const std::optional<std::vector<ShellOpening>>& openings, Shell& shell) {
    if (!options.type.empty()) {
        shell.type = options.type;
    }
    if (outline) {
        shell.outline = *outline;
    }
    if (options.rise) {
        shell.rise = *options.rise;
    }
    if (options.thickness) {
        shell.thickness = *options.thickness;
    }
    if (options.material == "none") {
        shell.material.reset();
    } else if (!options.material.empty()) {
        shell.material = options.material;
    }
    if (openings) {
        shell.openings = *openings;
    }
}

// Refuses a shell type that is not registered. False, with failed filled, when it is not.
bool checkShellType(const std::string& command, const std::string& type, Answer& failed) {
    if (type.empty() || findShellType(type) != nullptr) {
        return true;
    }
    failed = badArguments(command, "bad_arguments",
                          "There is no shell type " + type + ". The types are " + shellTypeList() + ". See plynth shell types.");
    return false;
}

// Lists the shell types.
Answer shellTypes() {
    Json types = Json::array();
    for (const ShellType* type : allShellTypes()) {
        Json entry = Json::object();
        entry["id"] = std::string(type->id());
        entry["name"] = std::string(type->name());
        entry["description"] = std::string(type->description());
        types.push_back(std::move(entry));
    }
    Json result = Json::object();
    result["types"] = std::move(types);
    return success("shell types", std::move(result));
}

// Adds a shell to a floor. It needs an outline.
Answer shellAdd(const RunContext& context, const ShellOptions& options) {
    const std::string command = "shell add";
    Answer failed;
    std::optional<std::vector<PlanXY>> outline;
    std::optional<std::vector<ShellOpening>> openings;
    if (!checkShellType(command, options.type, failed) || !readShellOutline(command, options, outline, failed) ||
        !readShellOpenings(command, options, openings, failed) ||
        !checkMaterial(command, context, options.library, options.material, failed)) {
        return failed;
    }
    if (!outline) {
        return badArguments(command, "bad_arguments", "Give the foot of the shell with --circle x,y,radius or --outline.");
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer refused;
        const Floor* floor = resolveFloor(command, document.plan(), options.floor, refused);
        if (floor == nullptr) {
            return refused;
        }
        Shell shell;
        applyShellOptions(options, outline, openings, shell);
        auto added = std::make_unique<AddShellCommand>(floor->id, shell);
        const AddShellCommand* raw = added.get();
        if (!runCommand(command, document, std::move(added), refused)) {
            return refused;
        }
        return success(command, shellEntryFor(document.plan(), raw->newShellId()));
    });
}

// Changes a shell as one step. What is left out stays; --door, --window or --no-openings replace all its openings.
Answer shellSet(const RunContext& context, const ShellOptions& options) {
    const std::string command = "shell set";
    if (options.type.empty() && options.outline.empty() && options.circle.empty() && !options.rise && !options.thickness &&
        options.material.empty() && options.doors.empty() && options.windows.empty() && !options.noOpenings) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --type, --circle, --outline, --rise, --thickness, --material, --door, "
                            "--window and --no-openings.");
    }
    Answer failed;
    std::optional<std::vector<PlanXY>> outline;
    std::optional<std::vector<ShellOpening>> openings;
    if (!checkShellType(command, options.type, failed) || !readShellOutline(command, options, outline, failed) ||
        !readShellOpenings(command, options, openings, failed) ||
        !checkMaterial(command, context, options.library, options.material, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const Shell* current = floor == nullptr ? nullptr : findShell(*floor, options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no shell " + options.id + "."));
        }
        Shell values = *current;
        applyShellOptions(options, outline, openings, values);
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetShellCommand>(options.id, values), refused)) {
            return refused;
        }
        return success(command, shellEntryFor(document.plan(), options.id));
    });
}

// Removes a shell.
Answer shellRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "shell remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveShellCommand>(options.id); },
        [&](const Plan&, const RemoveShellCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the shells of every floor, or of one floor with --floor.
Answer shellList(const RunContext& context, const ListOptions& options) {
    const std::string command = "shell list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Plan& plan = document.plan();
    if (!options.floor.empty() && findFloor(plan, options.floor) == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no floor " + options.floor + "."));
    }
    Json shells = Json::array();
    for (const Floor& floor : plan.floors) {
        if (!options.floor.empty() && floor.id != options.floor) {
            continue;
        }
        for (const Shell& shell : floor.shells) {
            shells.push_back(shellEntry(floor, shell));
        }
    }
    Json result = Json::object();
    result["shells"] = std::move(shells);
    return success(command, std::move(result));
}

// Adds the value options that decal add and decal set share.
void addDecalValueOptions(CLI::App& sub, DecalOptions& options) {
    sub.add_option("--decal", options.decal, "Id of the decal in the decal library, such as decal_water_stain. decal catalog lists them.")
        ->type_name("id");
    sub.add_option("--surface", options.surface, "What the decal sticks to. Default: wall when --wall is given.")
        ->type_name("wall|floor|ceiling")
        ->check(CLI::IsMember({"wall", "floor", "ceiling"}));
    sub.add_option("--wall", options.wall, "The wall of a wall decal. It must be on the same floor.")->type_name("id");
    sub.add_option("--side", options.side, "The face of the wall, as seen on the plan along the wall from its start.")
        ->type_name("left|right")
        ->check(CLI::IsMember({"left", "right"}));
    sub.add_option("--x", options.x, "Where the centre of the decal is on the plan, to the right, in metres.")
        ->type_name("metres");
    sub.add_option("--y", options.y, "Where the centre of the decal is on the plan, down, in metres.")->type_name("metres");
    sub.add_option("--z", options.z,
                   "Height of the centre above the floor's level, for a wall decal. Default: 1. A floor or ceiling decal has 0.")
        ->type_name("metres");
    sub.add_option("--width", options.width, "Width on the surface, 0.01 to 20 metres. Default: 0.5.")->type_name("metres");
    sub.add_option("--height", options.height, "Height on the surface, 0.01 to 20 metres. Default: 0.5.")->type_name("metres");
    sub.add_option("--rotation", options.rotation, "Turn in the surface's plane, in degrees. Default: 0.")
        ->type_name("degrees");
    addPartAssetOption(sub, "--asset", options.asset, "the decal");
}

// Adds the value options that shell add and shell set share.
void addShellValueOptions(CLI::App& sub, ShellOptions& options) {
    sub.add_option("--type", options.type, "Shell type: dome, cone or geodesic (see shell types). Default: dome.")
        ->type_name("id");
    sub.add_option("--circle", options.circle, "A round foot: x,y,radius in metres.")->type_name("x,y,r");
    sub.add_option("--segments", options.segments, "How many corners the round foot has, 8 to 128. Default: 32.")
        ->type_name("count");
    sub.add_option("--outline", options.outline, "A foot of any shape, at least three points, each as x,y in metres.")
        ->type_name("x,y ...")
        ->expected(1, -1);
    sub.add_option("--rise", options.rise, "Height of the top above the floor's level, 0.1 to 50 metres. Default: 3.")
        ->type_name("metres");
    sub.add_option("--thickness", options.thickness, "Thickness of the shell, 0.02 to 3 metres. Default: 0.3.")
        ->type_name("metres");
    sub.add_option("--material", options.material, "Material id of the shell, or none for the project's wall default.")
        ->type_name("id");
    sub.add_option("--door", options.doors, "A door through the shell: angle,width,height. Can be repeated.")
        ->type_name("a,w,h");
    sub.add_option("--window", options.windows, "A window through the shell: angle,width,height,sill. Can be repeated.")
        ->type_name("a,w,h,s");
    sub.add_flag("--no-openings", options.noOpenings, "Take every opening out of the shell.");
}

}

std::vector<CommandSpec> shapeCommands() {
    CommandSpec level;
    level.words = {"room", "level"};
    level.description = "Put a room's floor above or below the level of its floor, for a split level. Its walls, slab and "
                        "ceiling follow. An offset of 0 puts it back.";
    level.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RoomLevelOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the room.")->type_name("id")->required();
        sub.add_option("--offset", options->offset,
                       "Metres above the floor's level, or below it as a negative number, -3 to 3.")
            ->type_name("metres");
        return [options](const RunContext& context) { return roomLevel(context, *options); };
    };

    CommandSpec ceiling;
    ceiling.words = {"room", "ceiling"};
    ceiling.description = "Give a room its own ceiling height, taller or lower than its floor's. 'none' goes back to the floor's. "
                          "Above the floor's ceiling height, up to the ceiling of the floor above, the room is double height: the "
                          "floor above is cut away over it (see 'room gallery').";
    ceiling.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RoomCeilingOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the room.")->type_name("id")->required();
        sub.add_option("--height", options->height,
                       "Metres, from half to three times the floor's ceiling height, or none for the floor's.")
            ->type_name("metres|none");
        return [options](const RunContext& context) { return roomCeiling(context, *options); };
    };

    CommandSpec gallery;
    gallery.words = {"room", "gallery"};
    gallery.description = "Set the guard rail round the opening a double height room makes in the floor above: on or off, and its "
                          "railing style. What you leave out stays.";
    gallery.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<GalleryOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the room.")->type_name("id")->required();
        sub.add_option("--railing", options->railing, "A rail round the opening. Default: on.")
            ->type_name("on|off")
            ->check(CLI::IsMember({"on", "off"}));
        sub.add_option("--style", options->style, "Railing style id, or none for glass. Run 'railing styles' to list them.")
            ->type_name("id|none");
        return [options](const RunContext& context) { return roomGallery(context, *options); };
    };

    CommandSpec doubleHeight;
    doubleHeight.words = {"room", "double-height"};
    doubleHeight.description = "List the double height rooms as the build makes them, with the problems of the floor above.";
    doubleHeight.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Only the rooms of this floor.")->type_name("id");
        return [options](const RunContext& context) { return roomDoubleHeight(context, *options); };
    };

    CommandSpec steps;
    steps.words = {"floor", "steps"};
    steps.description = "Say whether doors between rooms at different levels of a floor get steps. They do by default.";
    steps.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<StepsOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Floor id. Default: the first floor.")->type_name("id");
        sub.add_option("--at-doors", options->atDoors, "Steps at doors between levels.")
            ->type_name("on|off")
            ->check(CLI::IsMember({"on", "off"}));
        return [options](const RunContext& context) { return floorSteps(context, *options); };
    };

    CommandSpec lean;
    lean.words = {"wall", "lean"};
    lean.description = "Tip a wall sideways or make it narrower toward the top. What you leave out stays; --off makes it "
                       "upright again.";
    lean.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<LeanOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the wall.")->type_name("id")->required();
        sub.add_option("--lean", options->lean,
                       "Degrees the top moves off the vertical, -45 to 45: toward the right side of the wall when positive.")
            ->type_name("degrees");
        sub.add_option("--batter", options->batter,
                       "Metres the top of each face is pulled in, or out when negative, -2 to 2. The top keeps at least 0.05 "
                       "metres.")
            ->type_name("metres");
        sub.add_flag("--off", options->off, "Make the wall upright and of constant thickness.");
        return [options](const RunContext& context) { return wallLean(context, *options); };
    };

    CommandSpec jali;
    jali.words = {"opening", "jali"};
    jali.description = "Make an opening a jali screen: a panel with a pattern cut through it. Choose a pattern from the "
                       "registry or a picture as the mask. What you leave out stays; --off takes the pattern off.";
    jali.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<JaliOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the opening.")->type_name("id")->required();
        sub.add_option("--pattern", options->pattern,
                       "A pattern id of the jali pattern registry, or image to use --image. Default: lattice.")
            ->type_name("id");
        sub.add_option("--image", options->image,
                       "A picture inside the project folder used as the mask, as a relative path with forward slashes.")
            ->type_name("path");
        sub.add_option("--thickness", options->thickness, "Thickness of the panel, 0.005 to 0.5 metres. Default: 0.05.")
            ->type_name("metres");
        sub.add_option("--depth", options->depth,
                       "How far the pattern is cut through, 0.002 metres up to the thickness. Default: 0.05.")
            ->type_name("metres");
        addPartAssetOption(sub, "--asset", options->asset, "the panel");
        sub.add_flag("--off", options->off, "Take the pattern off the opening.");
        return [options](const RunContext& context) { return openingJali(context, *options); };
    };

    CommandSpec decalAddSpec;
    decalAddSpec.words = {"decal", "add"};
    decalAddSpec.description = "Lay a decal (a stain, crack, leak or mark) on a wall, a floor or a ceiling.";
    decalAddSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<DecalOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("--floor", options->floor, "Floor id. Default: the first floor.")->type_name("id");
        addDecalValueOptions(sub, *options);
        return [options](const RunContext& context) { return decalAdd(context, *options); };
    };

    CommandSpec decalSetSpec;
    decalSetSpec.words = {"decal", "set"};
    decalSetSpec.description = "Change a decal: its library id, surface, place, size, turn or asset.";
    decalSetSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<DecalOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the decal.")->type_name("id")->required();
        addDecalValueOptions(sub, *options);
        return [options](const RunContext& context) { return decalSet(context, *options); };
    };

    CommandSpec decalRemoveSpec;
    decalRemoveSpec.words = {"decal", "remove"};
    decalRemoveSpec.description = "Remove a decal.";
    decalRemoveSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the decal.")->type_name("id")->required();
        return [options](const RunContext& context) { return decalRemove(context, *options); };
    };

    CommandSpec decalListSpec;
    decalListSpec.words = {"decal", "list"};
    decalListSpec.description = "List the decals with their values.";
    decalListSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Only the decals of this floor.")->type_name("id");
        return [options](const RunContext& context) { return decalList(context, *options); };
    };

    CommandSpec patternsSpec;
    patternsSpec.words = {"opening", "patterns"};
    patternsSpec.description = "List the jali patterns an opening can use, with the picture mask.";
    patternsSpec.setup = [](CLI::App&) -> Handler {
        return [](const RunContext& context) { return jaliPatterns(context); };
    };

    CommandSpec decalCatalogSpec;
    decalCatalogSpec.words = {"decal", "catalog"};
    decalCatalogSpec.description = "List the decals of the library: stains, cracks, leaks and dirt, with their default size.";
    decalCatalogSpec.setup = [](CLI::App&) -> Handler {
        return [](const RunContext& context) { return decalCatalog(context); };
    };

    CommandSpec decalRulesSpec;
    decalRulesSpec.words = {"decal", "rules"};
    decalRulesSpec.description = "List the rules that place decals by where they belong, such as under sills or near the ground.";
    decalRulesSpec.setup = [](CLI::App&) -> Handler {
        return [](const RunContext& context) { return decalRules(context); };
    };

    CommandSpec decalPlaceSpec;
    decalPlaceSpec.words = {"decal", "place"};
    decalPlaceSpec.description = "Lay decals on a floor by a rule. The same plan and seed give the same decals.";
    decalPlaceSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<PlaceOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Floor id. Default: the first floor.")->type_name("id");
        sub.add_option("--rule", options->rule, "A rule id from decal rules.")->type_name("id")->required();
        sub.add_option("--decal", options->decal, "A decal id from decal catalog. Default: the rule's own.")->type_name("id");
        sub.add_option("--seed", options->seed, "Number that decides the layout. Default: 1.")->type_name("number");
        return [options](const RunContext& context) { return decalPlace(context, *options); };
    };

    CommandSpec shellAddSpec;
    shellAddSpec.words = {"shell", "add"};
    shellAddSpec.description = "Add a shell building: one curved surface that is wall and roof together, such as a dome, "
                               "on a round or any other foot, with openings cut through it.";
    shellAddSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ShellOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("--floor", options->floor, "Floor id. Default: the first floor.")->type_name("id");
        addShellValueOptions(sub, *options);
        return [options](const RunContext& context) { return shellAdd(context, *options); };
    };

    CommandSpec shellSetSpec;
    shellSetSpec.words = {"shell", "set"};
    shellSetSpec.description = "Change a shell: its type, foot, rise, thickness, material or openings.";
    shellSetSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ShellOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the shell.")->type_name("id")->required();
        addShellValueOptions(sub, *options);
        return [options](const RunContext& context) { return shellSet(context, *options); };
    };

    CommandSpec shellTypesSpec;
    shellTypesSpec.words = {"shell", "types"};
    shellTypesSpec.description = "List the shell types: dome, cone and geodesic.";
    shellTypesSpec.setup = [](CLI::App&) -> Handler {
        return [](const RunContext&) { return shellTypes(); };
    };

    CommandSpec shellRemoveSpec;
    shellRemoveSpec.words = {"shell", "remove"};
    shellRemoveSpec.description = "Remove a shell with its openings.";
    shellRemoveSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the shell.")->type_name("id")->required();
        return [options](const RunContext& context) { return shellRemove(context, *options); };
    };

    CommandSpec shellListSpec;
    shellListSpec.words = {"shell", "list"};
    shellListSpec.description = "List the shells with their values.";
    shellListSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Only the shells of this floor.")->type_name("id");
        return [options](const RunContext& context) { return shellList(context, *options); };
    };

    return {level,          ceiling,         gallery,         doubleHeight,    steps,           lean,           jali,          decalAddSpec,    decalSetSpec,
            decalRemoveSpec, decalListSpec,  patternsSpec,    decalCatalogSpec, decalRulesSpec, decalPlaceSpec, shellAddSpec,   shellSetSpec,  shellRemoveSpec, shellListSpec, shellTypesSpec};
}

}

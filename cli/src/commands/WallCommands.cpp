#include "../PartAssetCommon.h"
#include "../CatalogCommon.h"
#include "../Common.h"
#include "WallFinishOptions.h"

#include <plynth/core/CurtainWalls.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/Snapping.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/commands/WallCommands.h>

#include <memory>
#include <optional>
#include <string>

namespace plynth::cli {

namespace {

struct AddOptions {
    std::string project;
    std::string from;
    std::string to;
    double thickness = kDefaultWallThickness;
    std::optional<double> height;
    bool noMerge = false;
};

// One end of a wall to draw: a point id, or a position.
struct EndOptions {
    std::string id;
    std::optional<double> x;
    std::optional<double> y;
};

struct DrawOptions {
    std::string project;
    std::string floor;
    EndOptions from;
    EndOptions to;
    double snap = 0.0;
    bool grid = false;
    std::optional<double> thickness;
    std::optional<double> height;
    bool noMerge = false;
};

struct SplitOptions {
    std::string project;
    std::string id;
    double offset = 0.0;
};

struct JoinOptions {
    std::string project;
    std::string id;
    std::string other;
};

struct SetOptions {
    std::string project;
    std::string id;
    std::optional<double> thickness;
    std::optional<double> bulge;
    std::string height; // a number in metres, or "none" to use the ceiling height
    std::string kind;   // solid, open, curtain or log
    std::string beam;   // a number in metres, or "none"
    std::string library;
    std::optional<double> mullionSpacing;
    std::optional<double> transomSpacing;
    std::optional<double> mullionWidth;
    std::optional<double> mullionDepth;
    std::string frameMaterial; // an id, or none
    std::string glassMaterial; // an id, or none
    std::string mullionAsset;  // an asset id, or none
    std::string panelAsset;    // an asset id, or none
    WallFinishOptions finish;  // half-timber and log options

    // Whether any curtain grid option was given.
    bool curtainGiven() const {
        return mullionSpacing || transomSpacing || mullionWidth || mullionDepth || !frameMaterial.empty() ||
               !glassMaterial.empty() || !mullionAsset.empty() || !panelAsset.empty();
    }
};

struct RemoveOptions {
    bool cascade = false;
    std::string project;
    std::string id;
};

struct ListOptions {
    std::string project;
    std::string floor;
};

// The wall entry for an id, read from the changed plan.
Json entryFor(const Plan& plan, const Id& id) {
    const Floor* floor = findFloorContaining(plan, id);
    return wallEntry(*floor, *findWall(*floor, id));
}

// Adds a wall between two points.
Answer wallAdd(const RunContext& context, const AddOptions& options) {
    return edit(
        "wall add", context, options.project,
        [&](const Plan&) {
            auto add = std::make_unique<AddWallCommand>(options.from, options.to, options.thickness, options.height);
            add->setMergeWalls(!options.noMerge);
            return add;
        },
        [&](const Plan& plan, const AddWallCommand& added) {
            Json result = entryFor(plan, added.wallId());
            result["merged_walls"] = added.mergedAwayWallIds();
            result["merged_points"] = added.mergedAwayPointIds();
            return result;
        });
}

// Says whether an end was given as exactly one of an id or a full position.
bool endIsWellFormed(const EndOptions& end) {
    const bool hasId = !end.id.empty();
    const bool hasPosition = end.x.has_value() || end.y.has_value();
    if (hasId) {
        return !hasPosition;
    }
    return end.x.has_value() && end.y.has_value();
}

// Turns an end into a wall end the way the app does: a point id is used as it is, a position is snapped
// first and then read with wallEndFromSnap. at is set to where the end lands, when known.
WallEnd makeEnd(const Floor& floor, const EndOptions& end, const SnapOptions& snapOptions, std::optional<Vec2>& at) {
    if (!end.id.empty()) {
        if (const Point* point = findPoint(floor, end.id)) {
            at = positionOf(*point);
        }
        return WallEnd::atPoint(end.id);
    }
    const SnapResult snap = snapPosition(floor, {*end.x, *end.y}, snapOptions);
    at = snap.position;
    return wallEndFromSnap(snap);
}

// Draws one wall, snapping its ends, in a single step.
Answer wallDraw(const RunContext& context, const DrawOptions& options) {
    const std::string name = "wall draw";
    if (!endIsWellFormed(options.from)) {
        return badArguments(name, "bad_arguments", "Give the start as --from <point id> or as --from-x and --from-y.");
    }
    if (!endIsWellFormed(options.to)) {
        return badArguments(name, "bad_arguments", "Give the end as --to <point id> or as --to-x and --to-y.");
    }
    return editProject(name, context, options.project, [&](Document& document) {
        Answer failed;
        const Floor* floor = resolveFloor(name, document.plan(), options.floor, failed);
        if (floor == nullptr) {
            return failed;
        }
        SnapOptions snapOptions;
        snapOptions.radius = options.snap;
        snapOptions.gridSize = options.grid ? document.project().settings.gridSize : 0.0;
        std::optional<Vec2> fromAt;
        std::optional<Vec2> toAt;
        const WallEnd from = makeEnd(*floor, options.from, snapOptions, fromAt);
        if (fromAt) {
            snapOptions.alignTo.push_back(*fromAt);
        }
        const WallEnd to = makeEnd(*floor, options.to, snapOptions, toAt);

        auto command = std::make_unique<DrawWallCommand>(floor->id, from, to, options.thickness, options.height);
        command->setMergeWalls(!options.noMerge);
        const DrawWallCommand* raw = command.get();
        if (!runCommand(name, document, std::move(command), failed)) {
            return failed;
        }
        Json result = entryFor(document.plan(), raw->wallId());
        result["new_points"] = raw->newPointIds();
        result["split_walls"] = raw->splitWallIds();
        result["new_rooms"] = raw->newRoomIds();
        result["merged_walls"] = raw->mergedAwayWallIds();
        result["merged_points"] = raw->mergedAwayPointIds();
        return success(name, std::move(result));
    });
}

// Splits a wall in two at a distance from its first point.
Answer wallSplit(const RunContext& context, const SplitOptions& options) {
    return edit(
        "wall split", context, options.project,
        [&](const Plan&) { return std::make_unique<SplitWallCommand>(options.id, options.offset); },
        [&](const Plan& plan, const SplitWallCommand& split) {
            const Floor* floor = findFloorContaining(plan, split.newPointId());
            Json walls = Json::array();
            walls.push_back(wallEntry(*floor, *findWall(*floor, options.id)));
            walls.push_back(wallEntry(*floor, *findWall(*floor, split.newWallId())));
            Json result = Json::object();
            result["point"] = pointEntry(*floor, *findPoint(*floor, split.newPointId()));
            result["walls"] = std::move(walls);
            return result;
        });
}

// Joins two straight walls that meet end to end into one wall.
Answer wallJoin(const RunContext& context, const JoinOptions& options) {
    return edit(
        "wall join", context, options.project,
        [&](const Plan&) { return std::make_unique<JoinWallsCommand>(options.id, options.other); },
        [&](const Plan& plan, const JoinWallsCommand& join) {
            Json result = entryFor(plan, join.keptWallId());
            result["removed_wall"] = join.removedWallId();
            result["removed_point"] = join.removedPointId();
            return result;
        });
}

// Reads a --height value: a number, or "none". Returns false when it is neither.
bool parseHeight(const std::string& text, std::optional<double>& height) {
    if (text == "none") {
        height.reset();
        return true;
    }
    try {
        std::size_t used = 0;
        const double value = std::stod(text, &used);
        if (used != text.size()) {
            return false;
        }
        height = value;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// Reads an asset option of a part: none clears it, an id must be in the library, not broken and measured. The asset
// is read before anything is opened for writing.
bool readCurtainAsset(const std::string& command, const RunContext& context, const std::string& library,
                      const std::string& assetId, std::optional<PartAsset>& chosen, Answer& failed) {
    chosen.reset();
    if (assetId.empty() || assetId == "none") {
        return true;
    }
    if (!checkIdArgument(command, assetId, failed)) {
        return false;
    }
    AssetInfo info;
    if (!readPartAssetInfo(command, context, library, assetId, info, failed)) {
        return false;
    }
    chosen = partAssetFor(info);
    if (!chosen) {
        failed = failure(command, fail(ErrorCode::InvalidValue,
                                       "The asset " + assetId + " has no measured size yet. Rescan the library first."));
        return false;
    }
    return true;
}

// Puts an asset option into a field: given empty leaves the field, none clears it, the same id keeps its look.
void applyCurtainAsset(const std::string& option, const std::optional<PartAsset>& chosen, std::optional<PartAsset>& field) {
    if (option.empty()) {
        return;
    }
    if (chosen && field && field->id == chosen->id) {
        return;
    }
    field = chosen;
}

// Checks a material option against the library. Nothing to check for none or empty.
bool checkCurtainMaterial(const std::string& command, const RunContext& context, const std::string& library,
                          const std::string& material, Answer& failed) {
    if (material.empty() || material == "none") {
        return true;
    }
    if (!checkIdArgument(command, material, failed)) {
        return false;
    }
    OpenedMaterialCatalog opened;
    if (!openMaterialCatalog(command, context, library, opened, failed)) {
        return false;
    }
    const MaterialForUse usable = materialForUse(*opened.catalog, material);
    if (!usable.status.ok()) {
        failed = failure(command, usable.status);
        return false;
    }
    return true;
}

// Puts a material option into a field: none clears it.
void applyCurtainMaterial(const std::string& option, std::optional<std::string>& field) {
    if (option == "none") {
        field.reset();
    } else if (!option.empty()) {
        field = option;
    }
}

// Changes the thickness and the bend of a wall. Several changes run as one step, so a refused one leaves the
// others unapplied.
Answer wallSet(const RunContext& context, const SetOptions& options) {
    const std::string name = "wall set";
    if (!options.thickness && !options.bulge && options.height.empty() && options.kind.empty() && options.beam.empty() &&
        !options.curtainGiven() && !options.finish.timberGiven() && !options.finish.logGiven()) {
        return badArguments(name, "bad_arguments",
                            "Give at least one of --thickness, --height, --bulge, --kind, --beam and the curtain, half-timber "
                            "and log options.");
    }
    std::optional<double> height;
    if (!options.height.empty() && !parseHeight(options.height, height)) {
        return badArguments(name, "bad_arguments", "The height must be a number in metres, or none.");
    }
    std::optional<WallKind> kind;
    if (!options.kind.empty()) {
        kind = wallKindFromName(options.kind);
        if (!kind) {
            return badArguments(name, "bad_arguments", "--kind is solid, open, curtain or log.");
        }
    }
    std::optional<double> beam;
    if (!options.beam.empty() && !parseHeight(options.beam, beam)) {
        return badArguments(name, "bad_arguments", "The beam must be a number in metres, or none.");
    }
    Answer refused;
    std::optional<PartAsset> mullionAsset;
    std::optional<PartAsset> panelAsset;
    if (!checkCurtainMaterial(name, context, options.library, options.frameMaterial, refused) ||
        !checkCurtainMaterial(name, context, options.library, options.glassMaterial, refused) ||
        !readCurtainAsset(name, context, options.library, options.mullionAsset, mullionAsset, refused) ||
        !readCurtainAsset(name, context, options.library, options.panelAsset, panelAsset, refused)) {
        return refused;
    }
    WallFinishRead finishRead;
    if (!readWallFinishOptions(name, context, options.library, options.finish, finishRead, refused)) {
        return refused;
    }
    return editProject(name, context, options.project, [&](Document& document) {
        auto group = std::make_unique<CommandGroup>("Change wall");
        if (options.thickness) {
            group->add(std::make_unique<SetWallThicknessCommand>(options.id, *options.thickness));
        }
        if (options.bulge) {
            group->add(std::make_unique<SetWallBulgeCommand>(options.id, *options.bulge));
        }
        if (!options.height.empty()) {
            group->add(std::make_unique<SetWallHeightCommand>(options.id, height));
        }
        if (kind || !options.beam.empty() || options.curtainGiven() || options.finish.logGiven()) {
            const Floor* floor = findFloorContaining(document.plan(), options.id);
            const Wall* current = floor == nullptr ? nullptr : findWall(*floor, options.id);
            if (current == nullptr) {
                return failure(name, fail(ErrorCode::NotFound, "There is no wall " + options.id + "."));
            }
            const WallKind newKind = kind.value_or(current->kind);
            std::optional<double> keptBeam = options.beam.empty() ? current->beam : beam;
            std::optional<CurtainGrid> grid;
            if (newKind == WallKind::Curtain) {
                CurtainGrid values = current->kind == WallKind::Curtain ? curtainGridOf(*current) : CurtainGrid{};
                if (options.mullionSpacing) {
                    values.mullionSpacing = *options.mullionSpacing;
                }
                if (options.transomSpacing) {
                    values.transomSpacing = *options.transomSpacing;
                }
                if (options.mullionWidth) {
                    values.mullionWidth = *options.mullionWidth;
                }
                if (options.mullionDepth) {
                    values.mullionDepth = *options.mullionDepth;
                }
                applyCurtainMaterial(options.frameMaterial, values.frameMaterial);
                applyCurtainMaterial(options.glassMaterial, values.glassMaterial);
                applyCurtainAsset(options.mullionAsset, mullionAsset, values.mullionAsset);
                applyCurtainAsset(options.panelAsset, panelAsset, values.panelAsset);
                grid = values;
                if (options.beam.empty()) {
                    keptBeam.reset();
                }
            } else if (options.curtainGiven()) {
                return badArguments(name, "bad_arguments", "The curtain options need a curtain wall: add --kind curtain.");
            }
            std::optional<LogWall> logs;
            Answer refusedLog;
            if (!logSettingsFor(name, *current, newKind, options.finish, finishRead, logs, refusedLog)) {
                return refusedLog;
            }
            if (newKind == WallKind::Log && options.beam.empty()) {
                keptBeam.reset();
            }
            group->add(std::make_unique<SetWallKindCommand>(options.id, newKind, keptBeam, grid, logs));
        }
        if (options.finish.timberGiven()) {
            const Floor* floor = findFloorContaining(document.plan(), options.id);
            const Wall* current = floor == nullptr ? nullptr : findWall(*floor, options.id);
            if (current == nullptr) {
                return failure(name, fail(ErrorCode::NotFound, "There is no wall " + options.id + "."));
            }
            Answer refusedTimber;
            if (!addHalfTimberChange(name, *current, options.finish, finishRead, *group, refusedTimber)) {
                return refusedTimber;
            }
        }
        Answer failed;
        if (!runCommand(name, document, std::move(group), failed)) {
            return failed;
        }
        return success(name, entryFor(document.plan(), options.id));
    });
}

// Removes a wall that no room or opening uses.
Answer wallRemove(const RunContext& context, const RemoveOptions& options) {
    if (options.cascade) {
        return removeCascade("wall remove", "wall", context, options.project, options.id);
    }
    if (auto refused = refuseStairId("wall remove", "wall", context, options.project, options.id)) {
        return *refused;
    }
    return edit(
        "wall remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveWallCommand>(options.id); },
        [&](const Plan&, const RemoveWallCommand&) { return removedJson({}, {}, {}, {}, {options.id}, {}); });
}

// Lists the walls of a floor.
Answer wallList(const RunContext& context, const ListOptions& options) {
    const std::string command = "wall list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Floor* floor = resolveFloor(command, document.plan(), options.floor, failed);
    if (floor == nullptr) {
        return failed;
    }
    Json walls = Json::array();
    for (const Wall& wall : floor->walls) {
        walls.push_back(wallEntry(*floor, wall));
    }
    Json result = Json::object();
    result["floor"] = floor->id;
    result["walls"] = std::move(walls);
    return success(command, std::move(result));
}

// Adds the options of one end of wall draw, with the given prefix ("from" or "to").
void addEndOptions(CLI::App& sub, EndOptions& end, const std::string& prefix, const std::string& what) {
    sub.add_option("--" + prefix, end.id, "Id of the point to use as the " + what + ".")->type_name("id");
    sub.add_option("--" + prefix + "-x", end.x, "Position to the right of the " + what + ", in metres.")
        ->type_name("metres");
    sub.add_option("--" + prefix + "-y", end.y, "Position down of the " + what + ", in metres.")
        ->type_name("metres");
}

}

std::vector<CommandSpec> wallCommands() {
    CommandSpec add;
    add.words = {"wall", "add"};
    add.description = "Add a straight wall between two points.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<AddOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--from", options->from, "Id of the first point.")->type_name("id")->required();
        sub.add_option("--to", options->to, "Id of the second point.")->type_name("id")->required();
        sub.add_option("--thickness", options->thickness, "Wall thickness in metres. Default: 0.2.")
            ->type_name("metres");
        sub.add_option("--height", options->height, "Wall height in metres. Default: the floor's ceiling height.")
            ->type_name("metres");
        sub.add_flag("--no-merge", options->noMerge,
                     "Keep the new wall separate even when it continues a straight wall of the same thickness and "
                     "height from an end point.");
        return [options](const RunContext& context) { return wallAdd(context, *options); };
    };

    CommandSpec draw;
    draw.words = {"wall", "draw"};
    draw.description = "Draw a wall between two places, snapping to points and walls like the app does.";
    draw.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<DrawOptions>();
        addProjectOption(sub, options->project);
        addEndOptions(sub, options->from, "from", "start");
        addEndOptions(sub, options->to, "to", "end");
        sub.add_option("--snap", options->snap,
                       "A position this close to a point or a wall snaps to it, and one this close to the x or y of a "
                       "point (or of the start) lines up with it, in metres. Default: 0 (exact).")
            ->type_name("metres");
        sub.add_flag("--grid", options->grid, "Snap new positions to the project grid.");
        sub.add_option("--thickness", options->thickness,
                       "Wall thickness in metres. Default: the thickness of the wall it starts from, else the one "
                       "it ends on, else 0.2.")
            ->type_name("metres");
        sub.add_option("--height", options->height, "Wall height in metres. Default: the floor's ceiling height.")
            ->type_name("metres");
        sub.add_option("--floor", options->floor, "Floor id. Default: the first floor.")->type_name("id");
        sub.add_flag("--no-merge", options->noMerge,
                     "Keep the new wall separate even when it continues a straight wall of the same thickness and "
                     "height from an end point.");
        return [options](const RunContext& context) { return wallDraw(context, *options); };
    };

    CommandSpec split;
    split.words = {"wall", "split"};
    split.description = "Split a straight wall in two at a distance from its first point.";
    split.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SplitOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the wall.")->type_name("id")->required();
        sub.add_option("--offset", options->offset, "Distance from the wall's first point, in metres.")
            ->type_name("metres")
            ->required();
        return [options](const RunContext& context) { return wallSplit(context, *options); };
    };

    CommandSpec join;
    join.words = {"wall", "join"};
    join.description = "Join two straight walls that meet end to end into one wall.";
    join.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<JoinOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the wall that is kept.")->type_name("id")->required();
        sub.add_option("other", options->other, "Id of the wall that is merged into it.")->type_name("id")->required();
        return [options](const RunContext& context) { return wallJoin(context, *options); };
    };

    CommandSpec set;
    set.words = {"wall", "set"};
    set.description = "Change a wall.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SetOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the wall.")->type_name("id")->required();
        sub.add_option("--thickness", options->thickness, "New wall thickness in metres.")->type_name("metres");
        sub.add_option("--bulge", options->bulge,
                       "How far the middle of the wall bends away from the straight line, in metres. Positive bends "
                       "to the right of the wall's direction. 0 straightens it.")
            ->type_name("metres");
        sub.add_option("--height", options->height, "Own height of the wall in metres, or none to use the ceiling height.")
            ->type_name("metres|none");
        sub.add_option("--kind", options->kind,
                       "What the wall is built as: solid, open for a side with no wall, only columns and an optional beam, "
                       "curtain for a glass grid with mullions, or log for stacked logs that cross at the corners.")
            ->type_name("solid|open|curtain|log");
        sub.add_option("--beam", options->beam, "Depth of a beam along the top of an open wall in metres, or none.")
            ->type_name("metres|none");
        addLibraryOption(sub, options->library);
        sub.add_option("--mullion-spacing", options->mullionSpacing,
                       "Curtain walls: distance between mullions, centre to centre, 0.3 to 6 metres. Default: 1.5.")
            ->type_name("metres");
        sub.add_option("--transom-spacing", options->transomSpacing,
                       "Curtain walls: distance between transoms, 0.3 to 6 metres, or 0 for none. Default: 0.")
            ->type_name("metres");
        sub.add_option("--mullion-width", options->mullionWidth,
                       "Curtain walls: width of mullions and transoms seen from the front, 0.01 to 0.5 metres. Default: 0.05.")
            ->type_name("metres");
        sub.add_option("--mullion-depth", options->mullionDepth,
                       "Curtain walls: depth of mullions and transoms across the wall, 0.02 to 1 metre. Default: 0.15.")
            ->type_name("metres");
        sub.add_option("--frame-material", options->frameMaterial,
                       "Curtain walls: material id of the mullions, sill, head and spandrels, or none for the frame default.")
            ->type_name("id|none");
        sub.add_option("--glass-material", options->glassMaterial,
                       "Curtain walls: material id of the glass, or none for the glass default.")
            ->type_name("id|none");
        sub.add_option("--mullion-asset", options->mullionAsset,
                       "Curtain walls: a library asset, modelled as an upright bar, that replaces every mullion, or none "
                       "for Plynth's mullions.")
            ->type_name("id|none");
        sub.add_option("--panel-asset", options->panelAsset,
                       "Curtain walls: a library asset that replaces the glass in every cell of the grid, or none for "
                       "Plynth's glass.")
            ->type_name("id|none");
        addWallFinishOptions(sub, options->finish);
        return [options](const RunContext& context) { return wallSet(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"wall", "remove"};
    remove.description = "Remove a wall that no room or opening uses.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_flag("--cascade", options->cascade, "Also remove the rooms that depend on it, and end points left loose.");
        sub.add_option("id", options->id, "Id of the wall.")->type_name("id")->required();
        return [options](const RunContext& context) { return wallRemove(context, *options); };
    };

    CommandSpec list;
    list.words = {"wall", "list"};
    list.description = "List the walls of a floor.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Floor id. Default: the first floor.")->type_name("id");
        return [options](const RunContext& context) { return wallList(context, *options); };
    };

    return {add, draw, split, join, set, remove, list};
}

}

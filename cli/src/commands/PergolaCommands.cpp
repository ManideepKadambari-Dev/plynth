#include "../CatalogCommon.h"
#include "../Common.h"
#include "../PartAssetCommon.h"

#include <plynth/core/Columns.h>
#include <plynth/core/Pergolas.h>
#include <plynth/core/commands/PergolaCommands.h>

#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

struct EditOptions {
    std::string project;
    std::string library;
    std::string floor;
    std::string id;
    std::vector<std::string> points;
    std::optional<double> height;
    std::string direction; // degrees or auto
    std::string postShape;
    std::optional<double> postWidth;
    std::optional<double> postSpacing;
    std::optional<double> beamDepth;
    std::optional<double> beamWidth;
    std::optional<double> rafterDepth;
    std::optional<double> rafterWidth;
    std::optional<double> rafterSpacing;
    std::optional<double> slatSpacing;
    std::string covering;     // none, slats or glass
    std::string material;     // an id, or none
    std::string postMaterial; // an id, or none
    std::string asset;        // a catalog asset id for the whole pergola, or none
    std::string postAsset;    // a catalog asset id for the posts, or none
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

// A material name, or null when none is set.
Json optionalJson(const std::optional<std::string>& value) {
    return value ? Json(*value) : Json(nullptr);
}

// The pergola entry: its values, the rafter direction used, the number of posts and ledger edges, and the build
// problems about it.
Json pergolaEntry(const Project& project, const Floor& floor, const Pergola& pergola) {
    Json entry = Json::object();
    entry["id"] = pergola.id;
    entry["floor"] = floor.id;
    Json outline = Json::array();
    for (const PlanXY& point : pergola.outline) {
        Json pair = Json::array();
        pair.push_back(point.x);
        pair.push_back(point.y);
        outline.push_back(std::move(pair));
    }
    entry["outline"] = std::move(outline);
    entry["height"] = pergola.height;
    entry["direction"] = pergola.direction ? Json(*pergola.direction) : Json(nullptr);
    entry["direction_used"] = rounded(pergolaDirection(pergola));
    entry["post_shape"] = pergola.postShape;
    entry["post_width"] = pergola.postWidth;
    entry["post_spacing"] = pergola.postSpacing;
    entry["beam_depth"] = pergola.beamDepth;
    entry["beam_width"] = pergola.beamWidth;
    entry["rafter_depth"] = pergola.rafterDepth;
    entry["rafter_width"] = pergola.rafterWidth;
    entry["rafter_spacing"] = pergola.rafterSpacing;
    entry["slat_spacing"] = pergola.slatSpacing;
    entry["covering"] = optionalJson(pergola.covering);
    entry["material"] = optionalJson(pergola.material);
    entry["post_material"] = optionalJson(pergola.postMaterial);
    entry["asset"] = partAssetJson(pergola.asset);
    entry["post_asset"] = partAssetJson(pergola.postAsset);
    entry["posts"] = static_cast<int>(pergolaPosts(project.plan, floor, pergola).size());
    int ledgers = 0;
    for (const bool onWall : pergolaWallEdges(floor, pergola)) {
        ledgers += onWall ? 1 : 0;
    }
    entry["ledger_edges"] = ledgers;
    entry["rafters"] = static_cast<int>(pergolaRafters(pergola).size());
    entry["battens"] = static_cast<int>(pergolaBattens(pergola).size());
    entry["problems"] = partMakerProblems(project, floor, "pergolas", pergola.id);
    return entry;
}

// The pergola entry for an id, read from the changed project.
Json entryFor(const Project& project, const Id& id) {
    const Floor* floor = findFloorContaining(project.plan, id);
    const Pergola* pergola = floor == nullptr ? nullptr : findPergola(*floor, id);
    if (pergola == nullptr) {
        return Json::object();
    }
    return pergolaEntry(project, *floor, *pergola);
}

// Reads x,y into a point. False when the text is not two numbers.
bool parsePoint(const std::string& text, PlanXY& point) {
    const auto comma = text.find(',');
    if (comma == std::string::npos) {
        return false;
    }
    const std::string first = text.substr(0, comma);
    const std::string second = text.substr(comma + 1);
    char* end = nullptr;
    point.x = std::strtod(first.c_str(), &end);
    if (first.empty() || *end != '\0') {
        return false;
    }
    point.y = std::strtod(second.c_str(), &end);
    return !second.empty() && *end == '\0';
}

// Reads the --points values, each holding one or more x,y separated by spaces or semicolons. False when any
// piece is not two numbers.
bool parseOutline(const std::vector<std::string>& values, std::vector<PlanXY>& outline) {
    outline.clear();
    for (const std::string& value : values) {
        std::string piece;
        for (std::size_t i = 0; i <= value.size(); ++i) {
            const char c = i < value.size() ? value[i] : ' ';
            if (c == ' ' || c == ';') {
                if (!piece.empty()) {
                    PlanXY point;
                    if (!parsePoint(piece, point)) {
                        return false;
                    }
                    outline.push_back(point);
                    piece.clear();
                }
            } else {
                piece += c;
            }
        }
    }
    return true;
}

// Checks one material id against the library. Nothing to check for none or empty.
bool checkMaterialId(const std::string& command, const RunContext& context, const std::string& libraryOption,
                     const std::string& material, Answer& failed) {
    if (material.empty() || material == "none") {
        return true;
    }
    if (!checkIdArgument(command, material, failed)) {
        return false;
    }
    OpenedMaterialCatalog opened;
    if (!openMaterialCatalog(command, context, libraryOption, opened, failed)) {
        return false;
    }
    const MaterialForUse usable = materialForUse(*opened.catalog, material);
    if (!usable.status.ok()) {
        failed = failure(command, usable.status);
        return false;
    }
    return true;
}

// Checks both material options.
bool checkMaterials(const std::string& command, const RunContext& context, const EditOptions& options, Answer& failed) {
    return checkMaterialId(command, context, options.library, options.material, failed) &&
           checkMaterialId(command, context, options.library, options.postMaterial, failed);
}

// Says whether any value option was given, for pergola set.
bool anyValue(const EditOptions& options) {
    return !options.points.empty() || options.height || !options.direction.empty() || !options.postShape.empty() ||
           options.postWidth || options.postSpacing || options.beamDepth || options.beamWidth || options.rafterDepth ||
           options.rafterWidth || options.rafterSpacing || options.slatSpacing || !options.covering.empty() || !options.material.empty() ||
           !options.postMaterial.empty() || !options.asset.empty() || !options.postAsset.empty();
}

// Reads --asset and --post-asset. False with failed filled for an asset that cannot be used.
bool chooseAssets(const std::string& command, const RunContext& context, const EditOptions& options,
                  PartAssetChoice& asset, PartAssetChoice& postAsset, Answer& failed) {
    return choosePartAsset(command, context, options.library, "--asset", options.asset, asset, failed) &&
           choosePartAsset(command, context, options.library, "--post-asset", options.postAsset, postAsset, failed);
}

// Puts a material option into a value: none clears it.
void applyMaterial(const std::string& text, std::optional<std::string>& material) {
    if (text == "none") {
        material.reset();
    } else if (!text.empty()) {
        material = text;
    }
}

// Puts the options that were given into a pergola. False, with failed filled, for a value that cannot be read.
bool applyOptions(const std::string& command, const EditOptions& options, Pergola& pergola, Answer& failed) {
    if (!options.points.empty() && !parseOutline(options.points, pergola.outline)) {
        failed = badArguments(command, "bad_arguments", "--points takes x,y pairs in metres, for example 0,0 4,0 4,3 0,3.");
        return false;
    }
    if (options.height) {
        pergola.height = *options.height;
    }
    if (options.direction == "auto") {
        pergola.direction.reset();
    } else if (!options.direction.empty()) {
        char* end = nullptr;
        const double degrees = std::strtod(options.direction.c_str(), &end);
        if (*end != '\0') {
            failed = badArguments(command, "bad_arguments", "--direction is a number of degrees, or auto.");
            return false;
        }
        pergola.direction = degrees;
    }
    if (!options.postShape.empty()) {
        pergola.postShape = options.postShape;
    }
    if (options.postWidth) {
        pergola.postWidth = *options.postWidth;
    }
    if (options.postSpacing) {
        pergola.postSpacing = *options.postSpacing;
    }
    if (options.beamDepth) {
        pergola.beamDepth = *options.beamDepth;
    }
    if (options.beamWidth) {
        pergola.beamWidth = *options.beamWidth;
    }
    if (options.rafterDepth) {
        pergola.rafterDepth = *options.rafterDepth;
    }
    if (options.rafterWidth) {
        pergola.rafterWidth = *options.rafterWidth;
    }
    if (options.rafterSpacing) {
        pergola.rafterSpacing = *options.rafterSpacing;
    }
    if (options.slatSpacing) {
        pergola.slatSpacing = *options.slatSpacing;
    }
    if (options.covering == "none") {
        pergola.covering.reset();
    } else if (!options.covering.empty()) {
        if (options.covering != "slats" && options.covering != "glass") {
            failed = badArguments(command, "bad_arguments", "--covering is none, slats or glass.");
            return false;
        }
        pergola.covering = options.covering;
    }
    applyMaterial(options.material, pergola.material);
    applyMaterial(options.postMaterial, pergola.postMaterial);
    return true;
}

// Adds a pergola over an outline. Options left out take the pergola defaults.
Answer pergolaAdd(const RunContext& context, const EditOptions& options) {
    const std::string command = "pergola add";
    if (options.points.empty()) {
        return badArguments(command, "bad_arguments", "Give --points, the outline of the pergola on the plan in metres.");
    }
    Pergola pergola;
    Answer failed;
    PartAssetChoice asset;
    PartAssetChoice postAsset;
    if (!applyOptions(command, options, pergola, failed) || !checkMaterials(command, context, options, failed) ||
        !chooseAssets(command, context, options, asset, postAsset, failed)) {
        return failed;
    }
    putPartAsset(pergola.asset, asset);
    putPartAsset(pergola.postAsset, postAsset);
    return editProject(command, context, options.project, [&](Document& document) {
        Answer refused;
        const Floor* floor = resolveFloor(command, document.plan(), options.floor, refused);
        if (floor == nullptr) {
            return refused;
        }
        auto added = std::make_unique<AddPergolaCommand>(floor->id, pergola);
        const AddPergolaCommand* raw = added.get();
        if (!runCommand(command, document, std::move(added), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), raw->newPergolaId()));
    });
}

// Changes the values of a pergola as one step. What is left out stays.
Answer pergolaSet(const RunContext& context, const EditOptions& options) {
    const std::string command = "pergola set";
    if (!anyValue(options)) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --points, --height, --direction, --post-shape, --post-width, "
                            "--post-spacing, --beam-depth, --beam-width, --rafter-depth, --rafter-width, "
                            "--rafter-spacing, --slat-spacing, --covering, --material, --post-material, --asset and "
                            "--post-asset.");
    }
    Answer failed;
    Pergola probe;
    PartAssetChoice asset;
    PartAssetChoice postAsset;
    if (!applyOptions(command, options, probe, failed) || !checkMaterials(command, context, options, failed) ||
        !chooseAssets(command, context, options, asset, postAsset, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const Pergola* current = floor == nullptr ? nullptr : findPergola(*floor, options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no pergola " + options.id + "."));
        }
        Pergola values = *current;
        putPartAsset(values.asset, asset);
        putPartAsset(values.postAsset, postAsset);
        Answer refused;
        if (!applyOptions(command, options, values, refused) ||
            !runCommand(command, document, std::make_unique<SetPergolaCommand>(options.id, values), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), options.id));
    });
}

// Removes a pergola.
Answer pergolaRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "pergola remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemovePergolaCommand>(options.id); },
        [&](const Plan&, const RemovePergolaCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the pergolas of every floor, or of one floor with --floor.
Answer pergolaList(const RunContext& context, const ListOptions& options) {
    const std::string command = "pergola list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Plan& plan = document.plan();
    if (!options.floor.empty() && findFloor(plan, options.floor) == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no floor " + options.floor + "."));
    }
    Json pergolas = Json::array();
    for (const Floor& floor : plan.floors) {
        if (!options.floor.empty() && floor.id != options.floor) {
            continue;
        }
        for (const Pergola& pergola : floor.pergolas) {
            pergolas.push_back(pergolaEntry(document.project(), floor, pergola));
        }
    }
    Json result = Json::object();
    result["pergolas"] = std::move(pergolas);
    return success(command, std::move(result));
}

// Adds the value options that pergola add and pergola set share.
void addValueOptions(CLI::App& sub, EditOptions& options, bool adding) {
    auto* points = sub.add_option("--points", options.points,
                                  "The outline on the plan: three or more x,y in metres, separated by spaces.")
                       ->type_name("x,y ...")
                       ->allow_extra_args();
    if (adding) {
        points->required();
    }
    sub.add_option("--height", options.height,
                   adding ? "Height of the underside of the beams above the floor, 1 to 8 metres. Default: 2.6."
                          : "Height of the underside of the beams above the floor, 1 to 8 metres.")
        ->type_name("metres");
    sub.add_option("--direction", options.direction,
                   "Direction the rafters run, degrees on the plan, or auto to span the short way. Default: auto.")
        ->type_name("degrees|auto");
    sub.add_option("--post-shape", options.postShape,
                   adding ? "Post shape, a column shape. See column list. Default: square." : "Post shape, a column shape.")
        ->type_name("id");
    sub.add_option("--post-width", options.postWidth,
                   adding ? "Width of a post, 0.05 to 2 metres. Default: 0.15." : "Width of a post, 0.05 to 2 metres.")
        ->type_name("metres");
    sub.add_option("--post-spacing", options.postSpacing,
                   adding ? "Most distance between posts along a free edge, 0.5 to 12 metres. Default: 3."
                          : "Most distance between posts along a free edge, 0.5 to 12 metres.")
        ->type_name("metres");
    sub.add_option("--beam-depth", options.beamDepth,
                   adding ? "Depth of the beams along the outline, 0.03 to 1 metre. Default: 0.2."
                          : "Depth of the beams along the outline, 0.03 to 1 metre.")
        ->type_name("metres");
    sub.add_option("--beam-width", options.beamWidth,
                   adding ? "Width of the beams, 0.03 to 1 metre. Default: 0.1." : "Width of the beams, 0.03 to 1 metre.")
        ->type_name("metres");
    sub.add_option("--rafter-depth", options.rafterDepth,
                   adding ? "Depth of the rafters, 0.02 to 0.5 metres. Default: 0.15." : "Depth of the rafters, 0.02 to 0.5 metres.")
        ->type_name("metres");
    sub.add_option("--rafter-width", options.rafterWidth,
                   adding ? "Width of the rafters, 0.02 to 0.5 metres. Default: 0.05." : "Width of the rafters, 0.02 to 0.5 metres.")
        ->type_name("metres");
    sub.add_option("--rafter-spacing", options.rafterSpacing,
                   adding ? "Most distance between rafter centres, 0.1 to 3 metres. Default: 0.4."
                          : "Most distance between rafter centres, 0.1 to 3 metres.")
        ->type_name("metres");
    sub.add_option("--slat-spacing", options.slatSpacing,
                   "Gap between battens laid across the rafters, 0.02 metres or more, 0 for none. Default: 0.")
        ->type_name("metres");
    sub.add_option("--covering", options.covering,
                   "What lies on top of the rafters: none, slats (battens, see --slat-spacing) or glass (one pane). Default: none.")
        ->type_name("none|slats|glass");
    sub.add_option("--material", options.material, "Material id for beams, rafters and battens, or none for the deck default.")
        ->type_name("id");
    sub.add_option("--post-material", options.postMaterial, "Material id for the posts, or none to match the beams.")
        ->type_name("id");
    addPartAssetOption(sub, "--asset", options.asset, "the whole pergola, over its outline's rectangle");
    addPartAssetOption(sub, "--post-asset", options.postAsset, "each post");
}

}

std::vector<CommandSpec> pergolaCommands() {
    CommandSpec add;
    add.words = {"pergola", "add"};
    add.description = "Add a pergola over an outline: posts at the corners and along free edges, beams along the outline "
                      "and rafters across it, open above. Edges against a wall get a ledger on the wall instead of posts.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("--floor", options->floor, "Id of the floor. Default: the first floor.")->type_name("id");
        addValueOptions(sub, *options, true);
        return [options](const RunContext& context) { return pergolaAdd(context, *options); };
    };

    CommandSpec set;
    set.words = {"pergola", "set"};
    set.description = "Change the outline, height, posts, beams, rafters or materials of a pergola.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the pergola.")->type_name("id")->required();
        addValueOptions(sub, *options, false);
        return [options](const RunContext& context) { return pergolaSet(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"pergola", "remove"};
    remove.description = "Remove a pergola.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the pergola.")->type_name("id")->required();
        return [options](const RunContext& context) { return pergolaRemove(context, *options); };
    };

    CommandSpec list;
    list.words = {"pergola", "list"};
    list.description = "List the pergolas with their values and build problems.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Only the pergolas of this floor.")->type_name("id");
        return [options](const RunContext& context) { return pergolaList(context, *options); };
    };

    return {add, set, remove, list};
}

}

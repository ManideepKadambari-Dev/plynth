#include "../CatalogCommon.h"
#include "../Common.h"
#include "../PartAssetCommon.h"

#include <plynth/core/Facade.h>
#include <plynth/core/OpeningAssets.h>
#include <plynth/core/OpeningShapes.h>
#include <plynth/core/TrimProfiles.h>
#include <plynth/core/Openings.h>
#include <plynth/core/commands/DeleteCommands.h>
#include <plynth/core/commands/FacadeCommands.h>
#include <plynth/core/commands/BandCommands.h>
#include <plynth/core/commands/FinishCommands.h>
#include <plynth/core/commands/OpeningCommands.h>
#include <plynth/core/commands/OpeningFitCommands.h>
#include <plynth/core/catalog/CatalogChecks.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/commands/PartAssetCommands.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <optional>

namespace plynth::cli {

namespace {

struct AddOptions {
    std::string project;
    std::string floor;
    std::string wall;
    std::optional<double> offset;
    std::optional<double> x;
    std::optional<double> y;
    double snap = 0.3;
    double step = 0.0;
    std::string type = "door";
    std::string shape = "rectangle";
    std::optional<double> width;
    std::optional<double> height;
    std::optional<double> sill;
    std::string hinge;
    std::string swing;
    std::string fill;
};

struct MoveOptions {
    std::string project;
    std::string id;
    std::string wall;
    std::optional<double> offset;
    std::optional<double> sill;
};

struct ResizeOptions {
    std::string project;
    std::string id;
    std::optional<double> width;
    std::optional<double> height;
    std::optional<double> offset;
    std::optional<double> sill;
};

struct SetOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string type;
    std::string shape;
    std::string hinge;
    std::string swing;
    std::string frame;
    std::string fill;
    std::string fit;
    std::string plynthFrame;
    std::string casing;
    std::string sill;
    std::string casingProfile;
    std::string depth;
    std::string surround;
    std::optional<double> surroundDepth;
    std::optional<double> surroundWidth;
    std::string surroundSide;
    std::string surroundProfile;
    std::string surroundBottom;
    std::string surroundMaterial;
    std::string surroundAsset;
    std::string corner;          // on or off
    std::string cornerPost;      // metres, or none
    std::string cornerPostAsset; // an asset id, or none
};

struct CornerAddOptions {
    std::string project;
    std::string point;
    std::optional<double> width;
    std::optional<double> secondWidth;
    std::optional<double> sill;
    std::optional<double> height;
    std::string fill;
    std::optional<double> post;
};

struct ShowOptions {
    std::string project;
    std::string id;
};

struct RemoveOptions {
    std::string project;
    std::string id;
};

struct ListOptions {
    std::string project;
    std::string floor;
    std::string wall;
};

// The opening entry for an id, read from the changed plan.
Json entryFor(const Plan& plan, const Id& id) {
    const Floor* floor = findFloorContaining(plan, id);
    return openingEntry(*floor, *findOpening(*floor, id));
}

// The opening with this id, or null with failed filled when there is none.
const Opening* resolveOpening(const std::string& command, const Plan& plan, const Id& id, Answer& failed) {
    const Floor* floor = findFloorContaining(plan, id);
    const Opening* opening = floor == nullptr ? nullptr : findOpening(*floor, id);
    if (opening == nullptr) {
        failed = failure(command, fail(ErrorCode::NotFound, "There is no opening " + id + "."));
    }
    return opening;
}

// Adds an opening, either on a named wall at an offset or at a place on the plan.
Answer openingAdd(const RunContext& context, const AddOptions& options) {
    const std::string command = "opening add";
    const bool byWall = !options.wall.empty() || options.offset.has_value();
    const bool byPlace = options.x.has_value() || options.y.has_value();
    if (byWall == byPlace) {
        return badArguments(command, "bad_arguments",
                            "Give either --wall and --offset, or --x and --y, but not both.");
    }
    if (byWall && (options.wall.empty() || !options.offset)) {
        return badArguments(command, "bad_arguments", "Give both --wall and --offset.");
    }
    if (byPlace && !(options.x && options.y)) {
        return badArguments(command, "bad_arguments", "Give both --x and --y.");
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer failed;
        const OpeningType type = openingTypeFromName(options.type).value_or(OpeningType::Door);
        Opening opening = defaultOpening(document.project().settings.defaults, type);
        opening.shape = options.shape;
        opening.width = options.width.value_or(opening.width);
        opening.height = options.height.value_or(opening.height);
        opening.sill = options.sill.value_or(opening.sill);
        if (!options.hinge.empty()) {
            opening.hinge = hingeEndFromName(options.hinge).value_or(opening.hinge);
        }
        if (!options.swing.empty()) {
            opening.swing = wallSideFromName(options.swing).value_or(opening.swing);
        }
        if (!options.fill.empty()) {
            std::optional<std::string> fill;
            if (options.fill != "none") {
                fill = options.fill;
            }
            if (const Status checked = checkOpeningFill(fill, type); !checked.ok()) {
                return failure(command, checked);
            }
            opening.fill = std::move(fill);
        }
        if (byWall) {
            opening.wall = options.wall;
            opening.offset = *options.offset;
        } else {
            const Floor* floor = resolveFloor(command, document.plan(), options.floor, failed);
            if (floor == nullptr) {
                return failed;
            }
            const OpeningSpot spot =
                placeOpeningAt(*floor, {*options.x, *options.y}, options.snap, opening.width, options.step);
            if (!spot.status.ok()) {
                return failure(command, spot.status);
            }
            opening.wall = spot.wall;
            opening.offset = spot.offset;
        }
        auto added = std::make_unique<AddOpeningCommand>(opening);
        const AddOpeningCommand* raw = added.get();
        if (!runCommand(command, document, std::move(added), failed)) {
            return failed;
        }
        return success(command, entryFor(document.plan(), raw->openingId()));
    });
}

// Moves an opening to another place on its wall or onto another wall. What is left out stays.
Answer openingMove(const RunContext& context, const MoveOptions& options) {
    const std::string command = "opening move";
    if (options.wall.empty() && !options.offset && !options.sill) {
        return badArguments(command, "bad_arguments", "Give at least one of --wall, --offset and --sill.");
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer failed;
        const Opening* current = resolveOpening(command, document.plan(), options.id, failed);
        if (current == nullptr) {
            return failed;
        }
        const Id wall = options.wall.empty() ? current->wall : options.wall;
        const double offset = options.offset.value_or(current->offset);
        const double sill = options.sill.value_or(current->sill);
        if (!runCommand(command, document, std::make_unique<MoveOpeningCommand>(options.id, wall, offset, sill),
                        failed)) {
            return failed;
        }
        return success(command, entryFor(document.plan(), options.id));
    });
}

// Gives an opening a new size. What is left out stays.
Answer openingResize(const RunContext& context, const ResizeOptions& options) {
    const std::string command = "opening resize";
    if (!options.width && !options.height) {
        return badArguments(command, "bad_arguments", "Give at least one of --width and --height.");
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer failed;
        const Opening* current = resolveOpening(command, document.plan(), options.id, failed);
        if (current == nullptr) {
            return failed;
        }
        auto resize = std::make_unique<ResizeOpeningCommand>(
            options.id, options.offset.value_or(current->offset), options.width.value_or(current->width),
            options.sill.value_or(current->sill), options.height.value_or(current->height));
        if (!runCommand(command, document, std::move(resize), failed)) {
            return failed;
        }
        return success(command, entryFor(document.plan(), options.id));
    });
}

// Checks the asset named by --frame the way the app's frame picker does: in the library, in the category the
// opening type takes, not broken and measured. Fills failed when it is not.
bool checkFrameOption(const std::string& command, const RunContext& context, const SetOptions& options,
                      OpeningType type, Answer& failed) {
    OpenedCatalog opened;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return false;
    }
    const Status checked = plynth::checkFrameAsset(*opened.catalog, options.frame, type);
    if (!checked.ok()) {
        failed = failure(command, checked);
        return false;
    }
    return true;
}

// True when any of the fitting options is given.
bool fittingGiven(const SetOptions& options) {
    return !options.fit.empty() || !options.plynthFrame.empty() || !options.casing.empty() ||
           !options.sill.empty() || !options.casingProfile.empty() || !options.depth.empty();
}

// True when any of the surround options is given.
bool surroundGiven(const SetOptions& options) {
    return !options.surround.empty() || options.surroundDepth || options.surroundWidth || !options.surroundSide.empty() ||
           !options.surroundProfile.empty() || !options.surroundBottom.empty() || !options.surroundMaterial.empty() ||
           !options.surroundAsset.empty();
}

// The surround an opening has once the given options are applied: empty for --surround off. What is left out stays,
// and an opening with no surround starts from the defaults. Fills failed on a value that cannot be read.
bool readSurround(const std::string& command, const SetOptions& options, const Opening& opening,
                  const PartAssetChoice& asset, std::optional<OpeningSurround>& surround, Answer& failed) {
    if (options.surround == "off") {
        if (options.surroundDepth || options.surroundWidth || !options.surroundSide.empty() ||
            !options.surroundProfile.empty() || !options.surroundBottom.empty() || !options.surroundMaterial.empty() ||
            !options.surroundAsset.empty()) {
            failed = badArguments(command, "bad_arguments", "--surround off takes no other surround option.");
            return false;
        }
        surround.reset();
        return true;
    }
    OpeningSurround values = opening.surround.value_or(OpeningSurround{});
    if (options.surroundDepth) {
        values.depth = *options.surroundDepth;
    }
    if (options.surroundWidth) {
        values.width = *options.surroundWidth;
    }
    if (!options.surroundSide.empty()) {
        if (options.surroundSide == "auto") {
            values.side.reset();
        } else {
            values.side = wallSideFromName(options.surroundSide);
        }
    }
    if (options.surroundProfile == "none") {
        values.profile.reset();
    } else if (!options.surroundProfile.empty()) {
        if (findTrimProfile(options.surroundProfile) == nullptr) {
            failed = failure(command, fail(ErrorCode::NotFound, "There is no profile " + options.surroundProfile +
                                                                    ". Run 'trim profiles' to list them."));
            return false;
        }
        values.profile = options.surroundProfile;
    }
    if (!options.surroundBottom.empty()) {
        values.bottom = options.surroundBottom == "on";
    }
    if (options.surroundMaterial == "none") {
        values.material.reset();
    } else if (!options.surroundMaterial.empty()) {
        if (!checkIdArgument(command, options.surroundMaterial, failed)) {
            return false;
        }
        values.material = options.surroundMaterial;
    }
    putPartAsset(values.asset, asset);
    surround = values;
    return true;
}

// True when any of the corner options is given.
bool cornerGiven(const SetOptions& options) {
    return !options.corner.empty() || !options.cornerPost.empty() || !options.cornerPostAsset.empty();
}

// Reads --corner-post: none, or a number of metres. False, with failed filled, for anything else.
bool readCornerPost(const std::string& command, const std::string& text, std::optional<double>& post, Answer& failed) {
    if (text == "none") {
        post.reset();
        return true;
    }
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || *end != '\0' || !std::isfinite(value)) {
        failed = badArguments(command, "bad_arguments", "--corner-post is a number in metres, or none.");
        return false;
    }
    post = value;
    return true;
}

// Reads the library info of the asset a corner post uses: the asset must be in the library and not broken.
bool readPostAssetInfo(const std::string& command, const RunContext& context, const std::string& libraryOption,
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

// Makes the PartAsset for --corner-post-asset before anything is opened for writing. chosen stays empty for no option and
// for none. False, with failed filled, for an unknown, broken or unmeasured asset.
bool chooseCornerPostAsset(const std::string& command, const RunContext& context, const SetOptions& options,
                           std::optional<PartAsset>& chosen, Answer& failed) {
    if (options.cornerPostAsset.empty() || options.cornerPostAsset == "none") {
        return true;
    }
    if (!checkIdArgument(command, options.cornerPostAsset, failed)) {
        return false;
    }
    AssetInfo info;
    if (!readPostAssetInfo(command, context, options.library, options.cornerPostAsset, info, failed)) {
        return false;
    }
    chosen = partAssetFor(info);
    if (!chosen) {
        failed = failure(command, fail(ErrorCode::InvalidValue, "The asset " + options.cornerPostAsset +
                                                                    " has no size yet, so it cannot be fitted."));
        return false;
    }
    return true;
}

// Turns on, off or auto into a trim switch: empty for auto.
std::optional<bool> switchValue(const std::string& text) {
    if (text == "on") {
        return true;
    }
    if (text == "off") {
        return false;
    }
    return std::nullopt;
}

// The depth of the door or window asset when one is set and measured, otherwise the 0.1 m of the fill Plynth
// builds. The app's depth buttons use the same rule.
double fillDepthOf(const std::string& command, const RunContext& context, const SetOptions& options,
                   const Opening& opening) {
    constexpr double kBuiltFillDepth = 0.1;
    if (!opening.frame) {
        return kBuiltFillDepth;
    }
    OpenedCatalog opened;
    Answer ignored;
    if (!openCatalog(command, context, options.library, opened, ignored)) {
        return kBuiltFillDepth;
    }
    const std::optional<AssetRecord> record = opened.catalog->asset(*opening.frame);
    return record && record->size.depth > 0.0 ? record->size.depth : kBuiltFillDepth;
}

// Reads --depth: a number in metres, outside, inside, centre or none. Fills failed when it is none of them.
bool readDepth(const std::string& command, const RunContext& context, const SetOptions& options, const Floor& floor,
               const Opening& opening, std::optional<double>& depth, Answer& failed) {
    if (options.depth == "none") {
        depth.reset();
        return true;
    }
    if (const auto face = openingFaceFromName(options.depth)) {
        depth = openingDepthAt(*face, floor, opening, fillDepthOf(command, context, options, opening));
        return true;
    }
    char* end = nullptr;
    const double value = std::strtod(options.depth.c_str(), &end);
    if (end == options.depth.c_str() || *end != '\0' || !std::isfinite(value)) {
        failed = badArguments(command, "bad_arguments",
                              "--depth is a number in metres, or outside, inside, centre or none.");
        return false;
    }
    depth = value;
    return true;
}

// The fitting an opening has once the given options are applied. What is left out stays. Fills failed on a bad value.
bool readFitting(const std::string& command, const RunContext& context, const SetOptions& options,
                 const Floor& floor, const Opening& opening, OpeningFitting& fitting, Answer& failed) {
    fitting = {opening.fit, opening.trim, opening.depth};
    if (!options.fit.empty()) {
        fitting.fit = openingFitFromName(options.fit).value_or(fitting.fit);
    }
    if (!options.plynthFrame.empty()) {
        fitting.trim.frame = switchValue(options.plynthFrame);
    }
    if (!options.casing.empty()) {
        fitting.trim.casing = switchValue(options.casing);
    }
    if (!options.sill.empty()) {
        fitting.trim.sill = switchValue(options.sill);
    }
    if (!options.casingProfile.empty()) {
        if (options.casingProfile == "none") {
            fitting.trim.casingProfile.reset();
        } else {
            if (findTrimProfile(options.casingProfile) == nullptr) {
                failed = failure(command, fail(ErrorCode::NotFound, "There is no casing profile " +
                                                                        options.casingProfile + "."));
                return false;
            }
            fitting.trim.casingProfile = options.casingProfile;
        }
    }
    if (!options.depth.empty()) {
        return readDepth(command, context, options, floor, opening, fitting.depth, failed);
    }
    return true;
}

// Changes the type, shape, hinge, swing, asset, fill, fit, trim or depth of an opening, as one step. What is left out
// stays.
Answer openingSet(const RunContext& context, const SetOptions& options) {
    const std::string command = "opening set";
    const bool styled = !options.type.empty() || !options.shape.empty() || !options.hinge.empty() || !options.swing.empty();
    if (!styled && options.frame.empty() && options.fill.empty() && !fittingGiven(options) && !surroundGiven(options) &&
        !cornerGiven(options)) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --type, --shape, --hinge, --swing, --frame, --fill, --fit, "
                            "--plynth-frame, --casing, --sill, --casing-profile, --depth, --corner, --corner-post, "
                            "--corner-post-asset and the --surround options.");
    }
    std::optional<double> cornerPost;
    std::optional<PartAsset> cornerAsset;
    {
        Answer failed;
        if (!options.cornerPost.empty() && !readCornerPost(command, options.cornerPost, cornerPost, failed)) {
            return failed;
        }
        if (!chooseCornerPostAsset(command, context, options, cornerAsset, failed)) {
            return failed;
        }
    }
    const bool namedAsset = !options.frame.empty() && options.frame != "auto" && options.frame != "generated";
    if (namedAsset) {
        Answer failed;
        if (!checkIdArgument(command, options.frame, failed)) {
            return failed;
        }
    }
    PartAssetChoice surroundAsset;
    if (options.surround != "off") {
        Answer failed;
        if (!choosePartAsset(command, context, options.library, "--surround-asset", options.surroundAsset, surroundAsset, failed)) {
            return failed;
        }
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer failed;
        const Opening* current = resolveOpening(command, document.plan(), options.id, failed);
        if (current == nullptr) {
            return failed;
        }
        OpeningStyle style{current->type, current->shape, current->hinge, current->swing};
        if (!options.type.empty()) {
            style.type = openingTypeFromName(options.type).value_or(style.type);
        }
        if (!options.shape.empty()) {
            style.shape = options.shape;
        }
        if (!options.hinge.empty()) {
            style.hinge = hingeEndFromName(options.hinge).value_or(style.hinge);
        }
        if (!options.swing.empty()) {
            style.swing = wallSideFromName(options.swing).value_or(style.swing);
        }
        auto group = std::make_unique<CommandGroup>("Change opening");
        if (styled) {
            group->add(std::make_unique<SetOpeningStyleCommand>(options.id, style));
        }
        if (namedAsset) {
            if (!checkFrameOption(command, context, options, style.type, failed)) {
                return failed;
            }
            group->add(std::make_unique<SetOpeningFrameCommand>(options.id, options.frame, false));
        } else if (!options.frame.empty()) {
            group->add(std::make_unique<SetOpeningFrameCommand>(options.id, std::nullopt, options.frame == "auto"));
        }
        if (!options.fill.empty()) {
            std::optional<std::string> fill;
            if (options.fill != "none") {
                fill = options.fill;
            }
            // Added after the style, so the fill is checked against the new type when --type changes too.
            group->add(std::make_unique<SetOpeningFillCommand>(options.id, std::move(fill)));
        }
        if (fittingGiven(options)) {
            OpeningFitting fitting;
            const Floor* floor = findFloorContaining(document.plan(), options.id);
            if (!readFitting(command, context, options, *floor, *current, fitting, failed)) {
                return failed;
            }
            // Added last, so the fit and trim are checked against the new type when --type changes too.
            group->add(std::make_unique<SetOpeningFittingCommand>(options.id, fitting));
        }
        if (surroundGiven(options)) {
            std::optional<OpeningSurround> surround;
            if (!readSurround(command, options, *current, surroundAsset, surround, failed)) {
                return failed;
            }
            group->add(std::make_unique<SetOpeningSurroundCommand>(options.id, surround));
        }
        if (!options.corner.empty() || !options.cornerPost.empty()) {
            const bool corner = options.corner.empty() ? current->corner : options.corner == "on";
            const std::optional<double> post = options.cornerPost.empty() ? current->cornerPost : cornerPost;
            group->add(std::make_unique<SetOpeningCornerCommand>(options.id, corner, post));
        }
        if (!options.cornerPostAsset.empty()) {
            group->add(std::make_unique<SetPartAssetCommand>(options.id, "corner_post", cornerAsset));
        }
        if (!runCommand(command, document, std::move(group), failed)) {
            return failed;
        }
        return success(command, entryFor(document.plan(), options.id));
    });
}

// Adds the two windows of a corner window at a corner point. One --width sets both widths unless --second-width is given.
Answer openingCornerAdd(const RunContext& context, const CornerAddOptions& options) {
    const std::string command = "opening corner add";
    CornerWindow window;
    window.point = options.point;
    if (options.width) {
        window.firstWidth = *options.width;
        window.secondWidth = *options.width;
    }
    if (options.secondWidth) {
        window.secondWidth = *options.secondWidth;
    }
    window.sill = options.sill.value_or(window.sill);
    window.height = options.height.value_or(window.height);
    window.post = options.post;
    if (!options.fill.empty() && options.fill != "none") {
        window.fill = options.fill;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        auto added = std::make_unique<AddCornerWindowCommand>(window);
        const AddCornerWindowCommand* raw = added.get();
        Answer failed;
        if (!runCommand(command, document, std::move(added), failed)) {
            return failed;
        }
        Json ids = Json::array();
        ids.push_back(raw->firstId());
        ids.push_back(raw->secondId());
        Json result = Json::object();
        result["ids"] = std::move(ids);
        result["first"] = entryFor(document.plan(), raw->firstId());
        result["second"] = entryFor(document.plan(), raw->secondId());
        return success(command, std::move(result));
    });
}

// Shows one opening with its fit, trim and depth.
Answer openingShow(const RunContext& context, const ShowOptions& options) {
    const std::string command = "opening show";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    if (resolveOpening(command, document.plan(), options.id, failed) == nullptr) {
        return failed;
    }
    return success(command, entryFor(document.plan(), options.id));
}

// Removes an opening.
Answer openingRemove(const RunContext& context, const RemoveOptions& options) {
    return removeCascade("opening remove", "opening", context, options.project, options.id);
}

// Lists the openings of a floor, optionally those on one wall, and how many of them do not fit.
Answer openingList(const RunContext& context, const ListOptions& options) {
    const std::string command = "opening list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Floor* floor = resolveFloor(command, document.plan(), options.floor, failed);
    if (floor == nullptr) {
        return failed;
    }
    if (!options.wall.empty() && findWall(*floor, options.wall) == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no wall " + options.wall + " on floor " +
                                                              floor->id + "."));
    }
    Json openings = Json::array();
    int problems = 0;
    for (const Opening& opening : floor->openings) {
        if (!options.wall.empty() && opening.wall != options.wall) {
            continue;
        }
        Json entry = openingEntry(*floor, opening);
        if (!entry.at("fits").get<bool>()) {
            ++problems;
        }
        openings.push_back(std::move(entry));
    }
    Json result = Json::object();
    result["floor"] = floor->id;
    result["openings"] = std::move(openings);
    result["problems"] = problems;
    return success(command, std::move(result));
}

// Lists the opening shapes that are registered. Needs no project.
Answer openingShapes(const RunContext&) {
    Json shapes = Json::array();
    for (const OpeningShape* shape : allOpeningShapes()) {
        Json entry = Json::object();
        entry["id"] = std::string(shape->id());
        entry["name"] = std::string(shape->name());
        entry["built_in"] = shape->builtIn();
        entry["size_rule"] = std::string(shape->sizeRule());
        shapes.push_back(std::move(entry));
    }
    Json result = Json::object();
    result["shapes"] = std::move(shapes);
    return success("opening shapes", std::move(result));
}

// Lists the opening fills that are registered and the opening types each fits. Needs no project.
Answer openingFills(const RunContext&) {
    Json fills = Json::array();
    for (const OpeningFill* fill : allOpeningFills()) {
        Json types = Json::array();
        for (const OpeningType type : {OpeningType::Door, OpeningType::Window, OpeningType::Plain}) {
            if (fill->fits(type)) {
                types.push_back(std::string(openingTypeName(type)));
            }
        }
        Json entry = Json::object();
        entry["id"] = std::string(fill->id());
        entry["name"] = std::string(fill->name());
        entry["types"] = std::move(types);
        entry["corner_glass"] = fill->cornerGlass();
        fills.push_back(std::move(entry));
    }
    Json result = Json::object();
    result["fills"] = std::move(fills);
    return success("opening fills", std::move(result));
}

}

std::vector<CommandSpec> openingCommands() {
    CommandSpec add;
    add.words = {"opening", "add"};
    add.description = "Add a door, window or plain opening on a wall.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<AddOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--wall", options->wall, "Id of the wall. Use with --offset.")->type_name("id");
        sub.add_option("--offset", options->offset,
                       "Distance from the wall's first point to the centre of the opening, along the wall, in metres.")
            ->type_name("metres");
        sub.add_option("--x", options->x, "Place on the plan, to the right, in metres. Use with --y.")
            ->type_name("metres");
        sub.add_option("--y", options->y, "Place on the plan, down, in metres. Use with --x.")->type_name("metres");
        sub.add_option("--snap", options->snap, "How far a wall may be from --x and --y, in metres. Default: 0.3.")
            ->type_name("metres");
        sub.add_option("--step", options->step, "Round the offset to a multiple of this, in metres. Default: 0.")
            ->type_name("metres");
        sub.add_option("--floor", options->floor, "Floor id for --x and --y. Default: the first floor.")
            ->type_name("id");
        sub.add_option("--type", options->type, "Opening type. Default: door.")
            ->type_name("door|window|plain")
            ->check(CLI::IsMember({"door", "window", "plain"}));
        sub.add_option("--shape", options->shape, "Shape id. Run 'opening shapes' to list them. Default: rectangle.")
            ->type_name("id");
        sub.add_option("--width", options->width, "Width in metres. Default: from the project defaults.")
            ->type_name("metres");
        sub.add_option("--height", options->height, "Height in metres. Default: from the project defaults.")
            ->type_name("metres");
        sub.add_option("--sill", options->sill, "Height of the bottom above the floor in metres.")
            ->type_name("metres");
        sub.add_option("--hinge", options->hinge, "The jamb a door hangs on. Default: start.")
            ->type_name("start|end")
            ->check(CLI::IsMember({"start", "end"}));
        sub.add_option("--swing", options->swing, "The side of the wall a door opens toward. Default: right.")
            ->type_name("left|right")
            ->check(CLI::IsMember({"left", "right"}));
        sub.add_option("--fill", options->fill,
                       "What Plynth builds when no catalog door or window is fitted: sliding_door, garage_door, "
                       "roller_shutter, bifold_door or double_door for a door, fixed_window, glass_wall or shop_front for "
                       "a window, or none for the type's own. Run 'opening fills' to list them.")
            ->type_name("id|none");
        return [options](const RunContext& context) { return openingAdd(context, *options); };
    };

    CommandSpec move;
    move.words = {"opening", "move"};
    move.description = "Move an opening along its wall, up or down, or onto another wall.";
    move.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<MoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the opening.")->type_name("id")->required();
        sub.add_option("--wall", options->wall, "Id of the wall to move it onto.")->type_name("id");
        sub.add_option("--offset", options->offset, "New distance along the wall to its centre, in metres.")
            ->type_name("metres");
        sub.add_option("--sill", options->sill, "New height of the bottom above the floor, in metres.")
            ->type_name("metres");
        return [options](const RunContext& context) { return openingMove(context, *options); };
    };

    CommandSpec resize;
    resize.words = {"opening", "resize"};
    resize.description = "Change the width or height of an opening.";
    resize.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ResizeOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the opening.")->type_name("id")->required();
        sub.add_option("--width", options->width, "New width in metres.")->type_name("metres");
        sub.add_option("--height", options->height, "New height in metres.")->type_name("metres");
        sub.add_option("--offset", options->offset, "New distance along the wall to its centre, in metres.")
            ->type_name("metres");
        sub.add_option("--sill", options->sill, "New height of the bottom above the floor, in metres.")
            ->type_name("metres");
        return [options](const RunContext& context) { return openingResize(context, *options); };
    };

    CommandSpec set;
    set.words = {"opening", "set"};
    set.description = "Change the type, shape, hinge, swing, asset, fill, fit, trim or depth of an opening.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SetOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the opening.")->type_name("id")->required();
        sub.add_option("--type", options->type, "New type.")
            ->type_name("door|window|plain")
            ->check(CLI::IsMember({"door", "window", "plain"}));
        sub.add_option("--shape", options->shape, "New shape id. Run 'opening shapes' to list them.")
            ->type_name("id");
        sub.add_option("--hinge", options->hinge, "The jamb a door hangs on.")
            ->type_name("start|end")
            ->check(CLI::IsMember({"start", "end"}));
        sub.add_option("--swing", options->swing, "The side of the wall a door opens toward.")
            ->type_name("left|right")
            ->check(CLI::IsMember({"left", "right"}));
        sub.add_option("--frame", options->frame,
                       "The door or window that fills it: a catalog asset id, auto for one the build picks, or "
                       "generated for the fill Plynth builds.")
            ->type_name("asset|auto|generated");
        sub.add_option("--fill", options->fill,
                       "What Plynth builds when no catalog door or window is fitted: sliding_door, garage_door, "
                       "roller_shutter, bifold_door or double_door for a door, fixed_window, glass_wall or shop_front for "
                       "a window, or none for the type's own. Run 'opening fills' to list them. Two glass walls that meet at a corner become corner glass with no post.")
            ->type_name("id|none");
        sub.add_option("--fit", options->fit,
                       "How the catalog door or window fills the opening: stretch, keep_proportions, repeat "
                       "(windows only) or leaf_only.")
            ->type_name("stretch|keep_proportions|repeat|leaf_only")
            ->check(CLI::IsMember({"stretch", "keep_proportions", "repeat", "leaf_only"}));
        sub.add_option("--plynth-frame", options->plynthFrame,
                       "Plynth's own frame round a catalog door or window. auto: on for leaf_only only.")
            ->type_name("on|off|auto")
            ->check(CLI::IsMember({"on", "off", "auto"}));
        sub.add_option("--casing", options->casing, "The casing round this opening. auto follows the project's trim.")
            ->type_name("on|off|auto")
            ->check(CLI::IsMember({"on", "off", "auto"}));
        sub.add_option("--sill", options->sill, "The window sill of this opening. auto follows the project's trim.")
            ->type_name("on|off|auto")
            ->check(CLI::IsMember({"on", "off", "auto"}));
        sub.add_option("--casing-profile", options->casingProfile,
                       "The trim profile of this opening's casing, or none for the project's.")
            ->type_name("id|none");
        sub.add_option("--depth", options->depth,
                       "Where the door or window sits across the wall: metres from the centre line toward the right "
                       "side, outside, inside or centre for flush with a face, or none for the default.")
            ->type_name("metres|outside|inside|centre|none");
        sub.add_option("--surround", options->surround,
                       "A projecting frame round the opening, standing out from one wall face. off takes it away. "
                       "Any of the --surround options turns it on with the defaults for what is left out.")
            ->type_name("on|off")
            ->check(CLI::IsMember({"on", "off"}));
        sub.add_option("--surround-depth", options->surroundDepth,
                       "How far the frame stands out from the wall face, 0.01 to 2 metres. Default: 0.25.")
            ->type_name("metres");
        sub.add_option("--surround-width", options->surroundWidth,
                       "The width of each side of the frame seen from the front, 0.02 to 2 metres. Default: 0.15.")
            ->type_name("metres");
        sub.add_option("--surround-side", options->surroundSide,
                       "The wall face of the frame, left or right as seen from the wall's first point toward its "
                       "second, or auto for the face that looks into no room.")
            ->type_name("left|right|auto")
            ->check(CLI::IsMember({"left", "right", "auto"}));
        sub.add_option("--surround-profile", options->surroundProfile,
                       "A trim profile swept round the opening instead of a plain box, or none for the box.")
            ->type_name("id|none");
        sub.add_option("--surround-bottom", options->surroundBottom,
                       "off leaves the bottom side of the frame out, for a door or a window with a sill below it.")
            ->type_name("on|off")
            ->check(CLI::IsMember({"on", "off"}));
        sub.add_option("--surround-material", options->surroundMaterial,
                       "Material id of the frame, or none for the project's wall default.")
            ->type_name("id|none");
        addPartAssetOption(sub, "--surround-asset", options->surroundAsset, "the surround, round the opening's outer outline");
        sub.add_option("--corner", options->corner,
                       "on makes a window join the window on the other wall at a corner, like corner glass with any "
                       "Plynth fill. off makes it a plain window again.")
            ->type_name("on|off")
            ->check(CLI::IsMember({"on", "off"}));
        sub.add_option("--corner-post", options->cornerPost,
                       "The width of the post at the corner, 0.02 to 0.5 metres, or none for glass to glass. Set on both "
                       "windows of a pair.")
            ->type_name("metres|none");
        sub.add_option("--corner-post-asset", options->cornerPostAsset,
                       "A library asset id to use for the corner post instead of Plynth's own, or none to build Plynth's "
                       "post again. Needs a corner window with a post.")
            ->type_name("asset|none");
        addLibraryOption(sub, options->library);
        return [options](const RunContext& context) { return openingSet(context, *options); };
    };

    CommandSpec cornerAdd;
    cornerAdd.words = {"opening", "corner", "add"};
    cornerAdd.description = "Add a corner window: two windows, one on each of the two walls that meet at a corner point, "
                            "joined across the corner. Prints both ids.";
    cornerAdd.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<CornerAddOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--point", options->point, "Id of the corner point where exactly two straight walls meet.")
            ->type_name("id")
            ->required();
        sub.add_option("--width", options->width,
                       "Width of the window on the wall with the lower id, in metres. Also the other window's width "
                       "unless --second-width is given. Default: 1.2.")
            ->type_name("metres");
        sub.add_option("--second-width", options->secondWidth,
                       "Width of the window on the other wall, in metres. Default: the --width value.")
            ->type_name("metres");
        sub.add_option("--sill", options->sill, "Height of the bottom above the floor in metres. Default: 0.9.")
            ->type_name("metres");
        sub.add_option("--height", options->height, "Height in metres. Default: 1.2.")->type_name("metres");
        sub.add_option("--fill", options->fill,
                       "What Plynth builds in both windows: a window fill id, or none for the window's own. Run 'opening "
                       "fills' to list them.")
            ->type_name("id|none");
        sub.add_option("--post", options->post,
                       "Width of a post at the corner, 0.02 to 0.5 metres. Default: none, glass to glass.")
            ->type_name("metres");
        return [options](const RunContext& context) { return openingCornerAdd(context, *options); };
    };

    CommandSpec show;
    show.words = {"opening", "show"};
    show.description = "Show one opening with its fit, trim and depth.";
    show.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ShowOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the opening.")->type_name("id")->required();
        return [options](const RunContext& context) { return openingShow(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"opening", "remove"};
    remove.description = "Remove an opening.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the opening.")->type_name("id")->required();
        return [options](const RunContext& context) { return openingRemove(context, *options); };
    };

    CommandSpec list;
    list.words = {"opening", "list"};
    list.description = "List the openings of a floor and how many do not fit.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Floor id. Default: the first floor.")->type_name("id");
        sub.add_option("--wall", options->wall, "Only the openings on this wall.")->type_name("id");
        return [options](const RunContext& context) { return openingList(context, *options); };
    };

    CommandSpec shapes;
    shapes.words = {"opening", "shapes"};
    shapes.description = "List the opening shapes.";
    shapes.setup = [](CLI::App&) -> Handler { return openingShapes; };

    CommandSpec fills;
    fills.words = {"opening", "fills"};
    fills.description = "List the opening fills: sliding door, fixed window, glass wall and any others registered.";
    fills.setup = [](CLI::App&) -> Handler { return openingFills; };

    // Commands that read shapes see the custom shapes of the library first.
    for (CommandSpec* spec : {&add, &set, &list, &show, &shapes}) {
        const auto inner = spec->setup;
        spec->setup = [inner](CLI::App& sub) -> Handler {
            const Handler handler = inner(sub);
            return [handler](const RunContext& context) {
                registerLibraryShapes();
                return handler(context);
            };
        };
    }

    return {add, move, resize, set, show, remove, list, shapes, fills, cornerAdd};
}

}

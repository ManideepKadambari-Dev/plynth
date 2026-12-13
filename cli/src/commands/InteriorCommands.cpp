#include "../CatalogCommon.h"
#include "../Common.h"
#include "../PartAssetCommon.h"

#include <plynth/core/CeilingFixtures.h>
#include <plynth/core/FalseCeilings.h>
#include <plynth/core/Items.h>
#include <plynth/core/LightOutput.h>
#include <plynth/core/Rooms.h>
#include <plynth/core/commands/CeilingFixtureCommands.h>
#include <plynth/core/commands/FalseCeilingCommands.h>
#include <plynth/core/commands/RemoveObjectCommands.h>

#include <cmath>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

struct CeilingOptions {
    std::string project;
    std::string library;
    std::string room;
    std::string style;
    std::optional<double> drop;
    std::optional<double> border;
    std::optional<double> step;
    std::string coveLight; // on or off
    std::optional<double> cofferSize;
    std::string material; // an id, or none
    std::string asset;    // a catalog asset id, or none
    bool none = false;
};

struct FixtureOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string room;
    std::string kind;
    std::string layout;
    std::optional<double> spacing;
    std::optional<int> count;
    std::optional<double> edgeOffset;
    std::string at;    // x,y or none
    std::optional<double> rotation;
    std::string power; // watts or default
    std::string material;
    std::string asset;
};

struct ListOptions {
    std::string project;
    std::string floor;
    std::string room;
};

// Rounds to a tenth of a millimetre so answers do not carry floating point noise.
double rounded(double value) {
    return std::round(value * 1e4) / 1e4;
}

// A name, or null when none is set.
Json optionalJson(const std::optional<std::string>& value) {
    return value ? Json(*value) : Json(nullptr);
}

// The false ceiling of a room in an answer: its values, the underside height and the build problems about it.
Json ceilingEntry(const Project& project, const Floor& floor, const Room& room) {
    Json entry = Json::object();
    entry["room"] = room.id;
    entry["floor"] = floor.id;
    if (room.falseCeiling) {
        const FalseCeiling& c = *room.falseCeiling;
        Json values = Json::object();
        values["style"] = c.style;
        values["drop"] = c.drop;
        values["border"] = c.border;
        values["step"] = c.step;
        values["cove_light"] = c.coveLight;
        values["coffer_size"] = c.cofferSize;
        values["material"] = optionalJson(c.material);
        values["asset"] = partAssetJson(c.asset);
        entry["false_ceiling"] = std::move(values);
    } else {
        entry["false_ceiling"] = nullptr;
    }
    entry["underside"] = rounded(roomCeilingUnderside(floor, room));
    entry["problems"] = partMakerProblems(project, floor, "false_ceilings", room.id);
    return entry;
}

// The fixture set entry: its values, the power each fixture gives, the place of every fixture and the build
// problems about it.
Json fixtureEntry(const Project& project, const Floor& floor, const FixtureSet& set) {
    Json entry = Json::object();
    entry["id"] = set.id;
    entry["floor"] = floor.id;
    entry["room"] = set.room;
    entry["kind"] = set.kind;
    entry["layout"] = set.layout;
    entry["spacing"] = set.spacing;
    entry["count"] = set.count;
    entry["edge_offset"] = set.edgeOffset;
    entry["at"] = set.at ? Json::array({set.at->x, set.at->y}) : Json(nullptr);
    entry["rotation"] = set.rotation;
    entry["power"] = set.power ? Json(*set.power) : Json(nullptr);
    const FixtureKind* kind = findFixtureKind(set.kind);
    entry["power_used"] = kind && kind->lights() ? Json(set.power.value_or(kind->defaultPower())) : Json(0.0);
    // The light each fixture really gives: its watts within its share of the room, as the build lights it.
    const std::vector<PlanXY> placed = fixturePositions(floor, set);
    const Room* inRoom = findRoom(floor, set.room);
    entry["lumens_each"] = kind && kind->lights() && inRoom != nullptr && !placed.empty()
                               ? Json(rounded(fixtureLumens(set.power.value_or(kind->defaultPower()), roomShape(floor, *inRoom).area,
                                                            placed.size())))
                               : Json(0.0);
    entry["material"] = optionalJson(set.material);
    entry["asset"] = partAssetJson(set.asset);
    Json places = Json::array();
    for (const PlanXY& p : fixturePositions(floor, set)) places.push_back(Json::array({rounded(p.x), rounded(p.y)}));
    entry["fixtures"] = static_cast<int>(places.size());
    entry["positions"] = std::move(places);
    entry["problems"] = partMakerProblems(project, floor, "ceiling_fixtures", set.id);
    return entry;
}

// The fixture set entry for an id, read from the changed project.
Json fixtureEntryFor(const Project& project, const Id& id) {
    const Floor* floor = findFloorContaining(project.plan, id);
    const FixtureSet* set = floor == nullptr ? nullptr : findFixtureSet(*floor, id);
    return set == nullptr ? Json::object() : fixtureEntry(project, *floor, *set);
}

// Checks a material id against the library. Nothing to check for none or empty.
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

// Puts a material option into a value: none clears it.
void applyMaterial(const std::string& text, std::optional<std::string>& material) {
    if (text == "none") {
        material.reset();
    } else if (!text.empty()) {
        material = text;
    }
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

// Says whether any value option was given, for ceiling set.
bool anyCeilingValue(const CeilingOptions& options) {
    return !options.style.empty() || options.drop || options.border || options.step || !options.coveLight.empty() ||
           options.cofferSize || !options.material.empty() || !options.asset.empty();
}

// Puts the ceiling options that were given into a false ceiling.
void applyCeiling(const CeilingOptions& options, FalseCeiling& ceiling) {
    if (!options.style.empty()) {
        ceiling.style = options.style;
    }
    if (options.drop) {
        ceiling.drop = *options.drop;
    }
    if (options.border) {
        ceiling.border = *options.border;
    }
    if (options.step) {
        ceiling.step = *options.step;
    }
    if (!options.coveLight.empty()) {
        ceiling.coveLight = options.coveLight == "on";
    }
    if (options.cofferSize) {
        ceiling.cofferSize = *options.cofferSize;
    }
    applyMaterial(options.material, ceiling.material);
}

// Sets, changes or removes the false ceiling of a room. Values left out keep what the room has, or the defaults.
Answer ceilingSet(const RunContext& context, const CeilingOptions& options) {
    const std::string command = "ceiling set";
    if (options.none && anyCeilingValue(options)) {
        return badArguments(command, "bad_arguments", "Give either --none or the values of the false ceiling, not both.");
    }
    if (!options.none && !anyCeilingValue(options)) {
        return badArguments(command, "bad_arguments",
                            "Give --none, or at least one of --style, --drop, --border, --step, --cove-light, "
                            "--coffer-size, --material and --asset.");
    }
    Answer failed;
    PartAssetChoice asset;
    if (!checkMaterialId(command, context, options.library, options.material, failed) ||
        !choosePartAsset(command, context, options.library, "--asset", options.asset, asset, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.room);
        const Room* room = floor == nullptr ? nullptr : findRoom(*floor, options.room);
        if (room == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no room " + options.room + "."));
        }
        std::optional<FalseCeiling> values;
        if (!options.none) {
            values = room->falseCeiling.value_or(FalseCeiling{});
            applyCeiling(options, *values);
            putPartAsset(values->asset, asset);
        }
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetFalseCeilingCommand>(options.room, values), refused)) {
            return refused;
        }
        const Floor* changed = findFloorContaining(document.plan(), options.room);
        return success(command, ceilingEntry(document.project(), *changed, *findRoom(*changed, options.room)));
    });
}

// Shows the false ceiling of a room.
Answer ceilingShow(const RunContext& context, const CeilingOptions& options) {
    const std::string command = "ceiling show";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Floor* floor = findFloorContaining(document.plan(), options.room);
    const Room* room = floor == nullptr ? nullptr : findRoom(*floor, options.room);
    if (room == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no room " + options.room + "."));
    }
    return success(command, ceilingEntry(document.project(), *floor, *room));
}

// Lists the false ceiling styles and the values each uses.
Answer ceilingStyles() {
    Json styles = Json::array();
    for (const FalseCeilingStyle* style : allFalseCeilingStyles()) {
        Json entry = Json::object();
        entry["id"] = std::string(style->id());
        entry["name"] = std::string(style->name());
        Json uses = Json::array({"drop"});
        if (style->usesBorder()) uses.push_back("border");
        if (style->usesStep()) uses.push_back("step");
        if (style->usesCoveLight()) uses.push_back("cove_light");
        if (style->usesCofferSize()) uses.push_back("coffer_size");
        entry["uses"] = std::move(uses);
        styles.push_back(std::move(entry));
    }
    Json result = Json::object();
    result["styles"] = std::move(styles);
    return success("ceiling styles", std::move(result));
}

// Says whether any value option was given, for fixture set.
bool anyFixtureValue(const FixtureOptions& options) {
    return !options.room.empty() || !options.kind.empty() || !options.layout.empty() || options.spacing || options.count ||
           options.edgeOffset || !options.at.empty() || options.rotation || !options.power.empty() ||
           !options.material.empty() || !options.asset.empty();
}

// Puts the fixture options that were given into a set. False, with failed filled, for a value that cannot be read.
bool applyFixture(const std::string& command, const FixtureOptions& options, FixtureSet& set, Answer& failed) {
    if (!options.room.empty()) {
        set.room = options.room;
    }
    if (!options.kind.empty()) {
        set.kind = options.kind;
    }
    if (!options.layout.empty()) {
        set.layout = options.layout;
    }
    if (options.spacing) {
        set.spacing = *options.spacing;
    }
    if (options.count) {
        set.count = *options.count;
    }
    if (options.edgeOffset) {
        set.edgeOffset = *options.edgeOffset;
    }
    if (options.at == "none") {
        set.at.reset();
    } else if (!options.at.empty()) {
        PlanXY point;
        if (!parsePoint(options.at, point)) {
            failed = badArguments(command, "bad_arguments", "--at takes x,y in metres, for example 2.5,1.8, or none.");
            return false;
        }
        set.at = point;
    }
    if (options.rotation) {
        set.rotation = *options.rotation;
    }
    if (options.power == "default") {
        set.power.reset();
    } else if (!options.power.empty()) {
        char* end = nullptr;
        const double watts = std::strtod(options.power.c_str(), &end);
        if (*end != '\0') {
            failed = badArguments(command, "bad_arguments", "--power is a number of watts, or default.");
            return false;
        }
        set.power = watts;
    }
    applyMaterial(options.material, set.material);
    return true;
}

// Adds a set of ceiling fixtures to a room. Options left out take the defaults.
Answer fixtureAdd(const RunContext& context, const FixtureOptions& options) {
    const std::string command = "fixture add";
    FixtureSet set;
    Answer failed;
    PartAssetChoice asset;
    if (!applyFixture(command, options, set, failed) ||
        !checkMaterialId(command, context, options.library, options.material, failed) ||
        !choosePartAsset(command, context, options.library, "--asset", options.asset, asset, failed)) {
        return failed;
    }
    putPartAsset(set.asset, asset);
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.room);
        if (floor == nullptr || findRoom(*floor, options.room) == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no room " + options.room + "."));
        }
        auto added = std::make_unique<AddFixtureSetCommand>(floor->id, set);
        const AddFixtureSetCommand* raw = added.get();
        Answer refused;
        if (!runCommand(command, document, std::move(added), refused)) {
            return refused;
        }
        return success(command, fixtureEntryFor(document.project(), raw->newFixtureSetId()));
    });
}

// Changes the values of a fixture set as one step. What is left out stays.
Answer fixtureSet(const RunContext& context, const FixtureOptions& options) {
    const std::string command = "fixture set";
    if (!anyFixtureValue(options)) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --room, --kind, --layout, --spacing, --count, --edge-offset, --at, "
                            "--rotation, --power, --material and --asset.");
    }
    Answer failed;
    FixtureSet probe;
    PartAssetChoice asset;
    if (!applyFixture(command, options, probe, failed) ||
        !checkMaterialId(command, context, options.library, options.material, failed) ||
        !choosePartAsset(command, context, options.library, "--asset", options.asset, asset, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const FixtureSet* current = floor == nullptr ? nullptr : findFixtureSet(*floor, options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no ceiling fixture set " + options.id + "."));
        }
        FixtureSet values = *current;
        putPartAsset(values.asset, asset);
        Answer refused;
        if (!applyFixture(command, options, values, refused) ||
            !runCommand(command, document, std::make_unique<SetFixtureSetCommand>(options.id, values), refused)) {
            return refused;
        }
        return success(command, fixtureEntryFor(document.project(), options.id));
    });
}

// Removes a fixture set.
Answer fixtureRemove(const RunContext& context, const FixtureOptions& options) {
    return edit(
        "fixture remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveFixtureSetCommand>(options.id); },
        [&](const Plan&, const RemoveFixtureSetCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the fixture sets of every floor, or of one floor or room.
Answer fixtureList(const RunContext& context, const ListOptions& options) {
    const std::string command = "fixture list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Plan& plan = document.plan();
    if (!options.floor.empty() && findFloor(plan, options.floor) == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no floor " + options.floor + "."));
    }
    Json sets = Json::array();
    for (const Floor& floor : plan.floors) {
        if (!options.floor.empty() && floor.id != options.floor) {
            continue;
        }
        for (const FixtureSet& set : floor.fixtures) {
            if (!options.room.empty() && set.room != options.room) {
                continue;
            }
            sets.push_back(fixtureEntry(document.project(), floor, set));
        }
    }
    Json result = Json::object();
    result["fixtures"] = std::move(sets);
    return success(command, std::move(result));
}

// Lists the fixture kinds with their size, power and whether they light or cut a false ceiling.
Answer fixtureKinds() {
    Json kinds = Json::array();
    for (const FixtureKind* kind : allFixtureKinds()) {
        Json entry = Json::object();
        entry["id"] = std::string(kind->id());
        entry["name"] = std::string(kind->name());
        const ItemSize size = kind->size();
        entry["size"] = Json{{"width", size.width}, {"depth", size.depth}, {"height", size.height}};
        entry["lights"] = kind->lights();
        entry["default_power"] = kind->defaultPower();
        entry["cuts_false_ceiling"] = kind->cutsFalseCeiling();
        kinds.push_back(std::move(entry));
    }
    Json result = Json::object();
    result["kinds"] = std::move(kinds);
    return success("fixture kinds", std::move(result));
}

// Adds the value options of ceiling set.
void addCeilingOptions(CLI::App& sub, CeilingOptions& options) {
    sub.add_option("--style", options.style, "Style: flat, stepped, cove or coffered. See ceiling styles. Default: flat.")
        ->type_name("id");
    sub.add_option("--drop", options.drop,
                   "How far the false ceiling hangs below the ceiling, above 0 and at most 2 metres, leaving at least "
                   "1.8 metres above the floor. Default: 0.3.")
        ->type_name("metres");
    sub.add_option("--border", options.border, "Width of the lower band along the walls, 0 to 10 metres. Default: 0.6.")
        ->type_name("metres");
    sub.add_option("--step", options.step,
                   "How much higher the middle is than the band, 0 to 1 metre, at most the drop less 0.02. Default: 0.1.")
        ->type_name("metres");
    sub.add_option("--cove-light", options.coveLight, "A hidden light strip in the cove. Default: on.")
        ->type_name("on|off")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--coffer-size", options.cofferSize, "Size of each coffer, 0.3 to 10 metres. Default: 1.2.")
        ->type_name("metres");
    sub.add_option("--material", options.material, "Material id for the false ceiling, or none for the room's ceiling material.")
        ->type_name("id");
    addPartAssetOption(sub, "--asset", options.asset, "the whole false ceiling, over the room (rectangular rooms only)");
    sub.add_flag("--none", options.none, "Remove the false ceiling.");
}

// Adds the value options that fixture add and fixture set share.
void addFixtureOptions(CLI::App& sub, FixtureOptions& options, bool adding) {
    auto* room = sub.add_option("--room", options.room, "Id of the room whose ceiling holds the fixtures.")->type_name("id");
    if (adding) {
        room->required();
    }
    sub.add_option("--kind", options.kind,
                   "Kind: downlight, supply_vent, return_vent, linear_diffuser, sprinkler, smoke_detector or "
                   "access_panel. See fixture kinds. Default: downlight.")
        ->type_name("id");
    sub.add_option("--layout", options.layout,
                   "grid (spacing apart, edge offset in from the walls), edge (along the walls), count (spread evenly) "
                   "or point (one at --at). Default: grid.")
        ->type_name("grid|edge|count|point")
        ->check(CLI::IsMember({"grid", "edge", "count", "point"}));
    sub.add_option("--spacing", options.spacing, "Distance between fixtures, 0.1 to 20 metres. Default: 1.2.")->type_name("metres");
    sub.add_option("--count", options.count, "Number of fixtures for the count layout, 0 to 500. Default: 4.")->type_name("n");
    sub.add_option("--edge-offset", options.edgeOffset, "Distance in from the walls, 0 to 10 metres. Default: 0.6.")
        ->type_name("metres");
    sub.add_option("--at", options.at, "Place of the one fixture of the point layout, or none for the middle of the room.")
        ->type_name("x,y|none");
    sub.add_option("--rotation", options.rotation, "Turn of each fixture, degrees clockwise on the plan. Default: 0.")
        ->type_name("degrees");
    sub.add_option("--power", options.power, "Watts of each downlight, 0 to 500, or default for the kind's. Default: default. A fixture gives light for up to 16 W, and less when its share of the room is smaller.")
        ->type_name("watts|default");
    sub.add_option("--material", options.material, "Material id for the fixtures, or none for the neutral look.")->type_name("id");
    addPartAssetOption(sub, "--asset", options.asset, "each fixture");
}

}

std::vector<CommandSpec> interiorCommands() {
    CommandSpec ceilingSetSpec;
    ceilingSetSpec.words = {"ceiling", "set"};
    ceilingSetSpec.description = "Give a room a false ceiling below its ceiling: a flat drop, a stepped edge, a cove with "
                                 "a hidden light, or coffers, with holes for the fixtures that cut it. --none removes it.";
    ceilingSetSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<CeilingOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("room", options->room, "Id of the room.")->type_name("id")->required();
        addCeilingOptions(sub, *options);
        return [options](const RunContext& context) { return ceilingSet(context, *options); };
    };

    CommandSpec ceilingShowSpec;
    ceilingShowSpec.words = {"ceiling", "show"};
    ceilingShowSpec.description = "Show the false ceiling of a room, the height of its underside and its build problems.";
    ceilingShowSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<CeilingOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("room", options->room, "Id of the room.")->type_name("id")->required();
        return [options](const RunContext& context) { return ceilingShow(context, *options); };
    };

    CommandSpec ceilingStylesSpec;
    ceilingStylesSpec.words = {"ceiling", "styles"};
    ceilingStylesSpec.description = "List the false ceiling styles and the values each uses.";
    ceilingStylesSpec.setup = [](CLI::App&) -> Handler { return [](const RunContext&) { return ceilingStyles(); }; };

    CommandSpec add;
    add.words = {"fixture", "add"};
    add.description = "Add a set of ceiling fixtures to a room: downlights, vents, diffusers, sprinklers, smoke detectors "
                      "or access panels, in a grid, along the walls, by count or at one point. They hang from the false "
                      "ceiling when the room has one, and downlights light the room.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<FixtureOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        addFixtureOptions(sub, *options, true);
        return [options](const RunContext& context) { return fixtureAdd(context, *options); };
    };

    CommandSpec set;
    set.words = {"fixture", "set"};
    set.description = "Change the room, kind, layout, spacing, count, power, material or asset of a fixture set.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<FixtureOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the fixture set.")->type_name("id")->required();
        addFixtureOptions(sub, *options, false);
        return [options](const RunContext& context) { return fixtureSet(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"fixture", "remove"};
    remove.description = "Remove a set of ceiling fixtures.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<FixtureOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the fixture set.")->type_name("id")->required();
        return [options](const RunContext& context) { return fixtureRemove(context, *options); };
    };

    CommandSpec list;
    list.words = {"fixture", "list"};
    list.description = "List the ceiling fixture sets with their values, the place of every fixture and build problems.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Only the sets of this floor.")->type_name("id");
        sub.add_option("--room", options->room, "Only the sets of this room.")->type_name("id");
        return [options](const RunContext& context) { return fixtureList(context, *options); };
    };

    CommandSpec kinds;
    kinds.words = {"fixture", "kinds"};
    kinds.description = "List the ceiling fixture kinds with their size and power.";
    kinds.setup = [](CLI::App&) -> Handler { return [](const RunContext&) { return fixtureKinds(); }; };

    return {ceilingSetSpec, ceilingShowSpec, ceilingStylesSpec, add, set, remove, list, kinds};
}

}

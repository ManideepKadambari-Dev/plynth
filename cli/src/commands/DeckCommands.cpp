#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/Decks.h>
#include <plynth/core/commands/DeckCommands.h>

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
    std::optional<double> top;
    std::optional<double> thickness;
    std::string material;      // an id, or none
    std::string skirt;         // on or off
    std::string skirtMaterial; // an id, or none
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

// Reads one "x,y" point in metres. False for anything else.
bool parsePoint(const std::string& text, PlanXY& point) {
    const std::size_t comma = text.find(',');
    if (comma == std::string::npos) {
        return false;
    }
    try {
        std::size_t used = 0;
        const std::string first = text.substr(0, comma);
        const std::string second = text.substr(comma + 1);
        point.x = std::stod(first, &used);
        if (used != first.size()) {
            return false;
        }
        point.y = std::stod(second, &used);
        return used == second.size() && std::isfinite(point.x) && std::isfinite(point.y);
    } catch (const std::exception&) {
        return false;
    }
}

// Reads the --points values into an outline. Each value is one point, or several split by spaces.
bool parseOutline(const std::vector<std::string>& values, std::vector<PlanXY>& outline) {
    outline.clear();
    for (const std::string& value : values) {
        std::istringstream words(value);
        std::string word;
        while (words >> word) {
            PlanXY point;
            if (!parsePoint(word, point)) {
                return false;
            }
            outline.push_back(point);
        }
    }
    return true;
}

// The area inside an outline, in square metres.
double outlineArea(const std::vector<PlanXY>& outline) {
    double twice = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const PlanXY& a = outline[i];
        const PlanXY& b = outline[(i + 1) % outline.size()];
        twice += a.x * b.y - b.x * a.y;
    }
    return std::fabs(twice) / 2.0;
}

// The deck entry shared by the deck commands: its values, its area, the railings standing on it and the problems
// the build would report.
Json deckEntry(const Project& project, const Floor& floor, const Deck& deck) {
    Json entry = Json::object();
    entry["id"] = deck.id;
    entry["floor"] = floor.id;
    Json outline = Json::array();
    for (const PlanXY& point : deck.outline) {
        Json pair = Json::array();
        pair.push_back(rounded(point.x));
        pair.push_back(rounded(point.y));
        outline.push_back(std::move(pair));
    }
    entry["outline"] = std::move(outline);
    entry["top"] = deck.top;
    entry["thickness"] = deck.thickness;
    entry["material"] = deck.material ? Json(*deck.material) : Json(nullptr);
    entry["skirt"] = deck.skirt;
    entry["skirt_material"] = deck.skirtMaterial ? Json(*deck.skirtMaterial) : Json(nullptr);
    entry["area"] = rounded(outlineArea(deck.outline));
    Json railings = Json::array();
    for (const Railing& railing : floor.railings) {
        if (railing.host && *railing.host == deck.id) {
            railings.push_back(railing.id);
        }
    }
    entry["railings"] = std::move(railings);
    entry["problems"] = partMakerProblems(project, floor, "decks", deck.id);
    return entry;
}

// The floor that holds a deck. Null when no floor does.
const Floor* floorOfDeck(const Plan& plan, const Id& id) {
    for (const Floor& floor : plan.floors) {
        if (findDeck(floor, id) != nullptr) {
            return &floor;
        }
    }
    return nullptr;
}

// The deck entry of a deck that is in the plan.
Json deckEntryById(const Project& project, const Id& id) {
    const Floor* floor = floorOfDeck(project.plan, id);
    if (floor == nullptr) {
        return Json::object();
    }
    return deckEntry(project, *floor, *findDeck(*floor, id));
}

// Checks one material id against the library, as material set does. Not used for none or nothing.
bool checkMaterialId(const std::string& command, const RunContext& context, const std::string& library,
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

// Checks the options before the project is opened: the points and both materials.
bool checkOptions(const std::string& command, const RunContext& context, const EditOptions& options,
                  std::vector<PlanXY>& outline, Answer& failed) {
    if (!parseOutline(options.points, outline)) {
        failed = badArguments(command, "bad_arguments", "Each point of --points must be two numbers in metres, as x,y.");
        return false;
    }
    return checkMaterialId(command, context, options.library, options.material, failed) &&
           checkMaterialId(command, context, options.library, options.skirtMaterial, failed);
}

// Puts the options that were given into a deck.
void applyOptions(const EditOptions& options, const std::vector<PlanXY>& outline, Deck& deck) {
    if (!options.points.empty()) {
        deck.outline = outline;
    }
    if (options.top) {
        deck.top = *options.top;
    }
    if (options.thickness) {
        deck.thickness = *options.thickness;
    }
    if (options.material == "none") {
        deck.material.reset();
    } else if (!options.material.empty()) {
        deck.material = options.material;
    }
    if (!options.skirt.empty()) {
        deck.skirt = options.skirt == "on";
    }
    if (options.skirtMaterial == "none") {
        deck.skirtMaterial.reset();
    } else if (!options.skirtMaterial.empty()) {
        deck.skirtMaterial = options.skirtMaterial;
    }
}

// Adds a deck to a floor.
Answer deckAdd(const RunContext& context, const EditOptions& options) {
    const std::string command = "deck add";
    std::vector<PlanXY> outline;
    Answer refused;
    if (!checkOptions(command, context, options, outline, refused)) {
        return refused;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer failed;
        const Floor* floor = resolveFloor(command, document.plan(), options.floor, failed);
        if (floor == nullptr) {
            return failed;
        }
        const Id floorId = floor->id;
        Deck deck;
        applyOptions(options, outline, deck);
        auto add = std::make_unique<AddDeckCommand>(floorId, deck);
        const AddDeckCommand* raw = add.get();
        if (!runCommand(command, document, std::move(add), failed)) {
            return failed;
        }
        return success(command, deckEntryById(document.project(), raw->newDeckId()));
    });
}

// Changes the values of a deck that were given.
Answer deckSet(const RunContext& context, const EditOptions& options) {
    const std::string command = "deck set";
    if (options.points.empty() && !options.top && !options.thickness && options.material.empty() &&
        options.skirt.empty() && options.skirtMaterial.empty()) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --points, --top, --thickness, --material, --skirt and "
                            "--skirt-material.");
    }
    std::vector<PlanXY> outline;
    Answer refused;
    if (!checkOptions(command, context, options, outline, refused)) {
        return refused;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer failed;
        const Floor* floor = floorOfDeck(document.plan(), options.id);
        if (floor == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no deck " + options.id + "."));
        }
        Deck values = *findDeck(*floor, options.id);
        applyOptions(options, outline, values);
        if (!runCommand(command, document, std::make_unique<SetDeckCommand>(options.id, values), failed)) {
            return failed;
        }
        return success(command, deckEntryById(document.project(), options.id));
    });
}

// Removes a deck. The railings that stood on it stay, on their own base height.
Answer deckRemove(const RunContext& context, const RemoveOptions& options) {
    const std::string command = "deck remove";
    return editProject(command, context, options.project, [&](Document& document) {
        Json unhosted = Json::array();
        if (const Floor* floor = floorOfDeck(document.plan(), options.id)) {
            for (const Railing& railing : floor->railings) {
                if (railing.host && *railing.host == options.id) {
                    unhosted.push_back(railing.id);
                }
            }
        }
        Answer failed;
        if (!runCommand(command, document, std::make_unique<RemoveDeckCommand>(options.id), failed)) {
            return failed;
        }
        Json result = Json::object();
        result["removed"] = options.id;
        result["unhosted_railings"] = std::move(unhosted);
        return success(command, std::move(result));
    });
}

// Lists the decks of one floor or of every floor.
Answer deckList(const RunContext& context, const ListOptions& options) {
    const std::string command = "deck list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Plan& plan = document.plan();
    if (!options.floor.empty() && findFloor(plan, options.floor) == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no floor " + options.floor + "."));
    }
    Json decks = Json::array();
    for (const Floor& floor : plan.floors) {
        if (!options.floor.empty() && floor.id != options.floor) {
            continue;
        }
        for (const Deck& deck : floor.decks) {
            decks.push_back(deckEntry(document.project(), floor, deck));
        }
    }
    Json result = Json::object();
    result["decks"] = std::move(decks);
    return success(command, std::move(result));
}

// The options deck add and deck set share, except --points.
void addEditOptions(CLI::App& sub, EditOptions& options) {
    addProjectOption(sub, options.project);
    addLibraryOption(sub, options.library);
    sub.add_option("--top", options.top, "Height of the deck's top above the floor's level, 0 to 10 metres.")
        ->type_name("metres");
    sub.add_option("--thickness", options.thickness, "Thickness of the boards or slab, 0.05 to 1 metre.")
        ->type_name("metres");
    sub.add_option("--material", options.material, "Material id for the deck, or none.")->type_name("id");
    sub.add_option("--skirt", options.skirt, "Close the space under the deck down to the ground.")
        ->type_name("on|off")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--skirt-material", options.skirtMaterial, "Material id for the skirt, or none.")->type_name("id");
}

}

std::vector<CommandSpec> deckCommands() {
    CommandSpec add;
    add.words = {"deck", "add"};
    add.description = "Add a deck, porch or terrace floor outside the walls, drawn as an outline.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        sub.add_option("--floor", options->floor, "Floor the deck stands on. Default: the first floor.")
            ->type_name("id");
        sub.add_option("--points", options->points, "The outline, at least three points, each as x,y in metres.")
            ->type_name("x,y ...")
            ->expected(1, -1)
            ->required();
        addEditOptions(sub, *options);
        return [options](const RunContext& context) { return deckAdd(context, *options); };
    };
    CommandSpec set;
    set.words = {"deck", "set"};
    set.description = "Change the outline, top, thickness, skirt or materials of a deck.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        sub.add_option("id", options->id, "Deck id.")->type_name("id")->required();
        sub.add_option("--points", options->points, "A new outline, at least three points, each as x,y in metres.")
            ->type_name("x,y ...")
            ->expected(1, -1);
        addEditOptions(sub, *options);
        return [options](const RunContext& context) { return deckSet(context, *options); };
    };
    CommandSpec remove;
    remove.words = {"deck", "remove"};
    remove.description = "Remove a deck. Railings on it stay where they are.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Deck id.")->type_name("id")->required();
        return [options](const RunContext& context) { return deckRemove(context, *options); };
    };
    CommandSpec list;
    list.words = {"deck", "list"};
    list.description = "List the decks with their outline, area, railings and problems.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Only the decks of this floor.")->type_name("id");
        return [options](const RunContext& context) { return deckList(context, *options); };
    };

    return {add, set, remove, list};
}

}

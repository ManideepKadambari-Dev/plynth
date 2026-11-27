#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/Dormers.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/commands/DormerCommands.h>

#include <cmath>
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
    std::optional<double> x;
    std::optional<double> y;
    std::string kind;
    std::optional<double> width;
    std::optional<double> depth;
    std::optional<double> pitch;
    std::optional<double> windowWidth;
    std::optional<double> windowHeight;
    std::optional<double> windowSill;
    std::string material;     // an id, or none
    std::string roofMaterial; // an id, or none
};

struct RemoveOptions {
    std::string project;
    std::string id;
};

struct ListOptions {
    std::string project;
    std::string floor;
};

// Rounds to a tenth of a millimetre so answers do not carry floating point noise, and never gives minus zero.
double rounded(double value) {
    return std::round(value * 1e4) / 1e4 + 0.0;
}

// A world position or direction turned back to the plan, as [x, y].
Json planJson(const Vec2& world) {
    Json json = Json::array();
    json.push_back(rounded(world.x));
    json.push_back(rounded(-world.y));
    return json;
}

// Optional text as a JSON string, or null.
Json optionalJson(const std::optional<std::string>& text) {
    return text ? Json(*text) : Json(nullptr);
}

// The dormer entry shared by the dormer commands: its values, where it stands on the roof and whether it fits.
Json dormerEntry(const Plan& plan, const Floor& floor, const Dormer& dormer) {
    const DormerPlacement placement = dormerPlacement(plan, floor, dormer, floorElevations(plan));
    const bool placed = !placement.footprint.empty();
    Json entry = Json::object();
    entry["id"] = dormer.id;
    entry["floor"] = floor.id;
    entry["kind"] = dormer.type;
    entry["x"] = dormer.x;
    entry["y"] = dormer.y;
    entry["width"] = dormer.width;
    entry["depth"] = dormer.depth;
    entry["pitch"] = dormer.pitch;
    entry["window_width"] = dormer.windowWidth;
    entry["window_height"] = dormer.windowHeight;
    entry["window_sill"] = dormer.windowSill;
    entry["material"] = optionalJson(dormer.material);
    entry["roof_material"] = optionalJson(dormer.roofMaterial);
    if (placed) {
        Json roof = Json::object();
        roof["index"] = placement.roofIndex;
        roof["section"] = nullptr;
        for (const RoofArea& area : roofAreasOf(plan, floor.id)) {
            if (area.index == placement.roofIndex && !area.section.empty()) {
                roof["section"] = area.section;
            }
        }
        entry["roof"] = std::move(roof);
        entry["front"] = planJson(placement.front);
        entry["facing"] = planJson(placement.facing);
        entry["foot_z"] = rounded(placement.footZ);
    } else {
        entry["roof"] = nullptr;
        entry["front"] = nullptr;
        entry["facing"] = nullptr;
        entry["foot_z"] = nullptr;
    }
    Json footprint = Json::array();
    for (const Vec2& point : placement.footprint) {
        footprint.push_back(planJson(point));
    }
    entry["footprint"] = std::move(footprint);
    entry["fits"] = placement.status.ok();
    entry["problem"] = placement.status.ok() ? Json(nullptr) : Json(placement.status.message);
    return entry;
}

// The dormer entry of a dormer that is in the plan.
Json dormerEntryById(const Plan& plan, const Id& id) {
    for (const Floor& floor : plan.floors) {
        if (const Dormer* dormer = findDormer(floor, id)) {
            return dormerEntry(plan, floor, *dormer);
        }
    }
    return Json::object();
}

// Checks one material id against the library, as material set does. Not used for none.
bool checkMaterialId(const std::string& command, const RunContext& context, const std::string& library,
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

// Checks both material options against the library.
bool checkMaterials(const std::string& command, const RunContext& context, const EditOptions& options,
                    Answer& failed) {
    return checkMaterialId(command, context, options.library, options.material, failed) &&
           checkMaterialId(command, context, options.library, options.roofMaterial, failed);
}

// Puts a material option into a dormer's material: none clears it, an id sets it, empty leaves it.
void applyMaterial(const std::string& option, std::optional<std::string>& material) {
    if (option == "none") {
        material.reset();
    } else if (!option.empty()) {
        material = option;
    }
}

// Puts the options that were given into a dormer.
void applyOptions(const EditOptions& options, Dormer& dormer) {
    dormer.x = options.x.value_or(dormer.x);
    dormer.y = options.y.value_or(dormer.y);
    if (!options.kind.empty()) {
        dormer.type = options.kind;
    }
    dormer.width = options.width.value_or(dormer.width);
    dormer.depth = options.depth.value_or(dormer.depth);
    dormer.pitch = options.pitch.value_or(dormer.pitch);
    dormer.windowWidth = options.windowWidth.value_or(dormer.windowWidth);
    dormer.windowHeight = options.windowHeight.value_or(dormer.windowHeight);
    dormer.windowSill = options.windowSill.value_or(dormer.windowSill);
    applyMaterial(options.material, dormer.material);
    applyMaterial(options.roofMaterial, dormer.roofMaterial);
}

// Adds a dormer to a pitched roof of a floor. It is refused when it does not fit there.
Answer dormerAdd(const RunContext& context, const EditOptions& options) {
    const std::string command = "dormer add";
    Answer refused;
    if (!checkMaterials(command, context, options, refused)) {
        return refused;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer failed;
        const Floor* floor = resolveFloor(command, document.plan(), options.floor, failed);
        if (floor == nullptr) {
            return failed;
        }
        Dormer dormer;
        applyOptions(options, dormer);
        auto add = std::make_unique<AddDormerCommand>(floor->id, dormer);
        const AddDormerCommand* raw = add.get();
        if (!runCommand(command, document, std::move(add), failed)) {
            return failed;
        }
        return success(command, dormerEntryById(document.plan(), raw->newDormerId()));
    });
}

// Changes the values of a dormer that were given, as one step.
Answer dormerSet(const RunContext& context, const EditOptions& options) {
    const std::string command = "dormer set";
    if (!options.x && !options.y && options.kind.empty() && !options.width && !options.depth && !options.pitch &&
        !options.windowWidth && !options.windowHeight && !options.windowSill && options.material.empty() &&
        options.roofMaterial.empty()) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --x, --y, --kind, --width, --depth, --pitch, --window-width, "
                            "--window-height, --window-sill, --material and --roof-material.");
    }
    Answer refused;
    if (!checkMaterials(command, context, options, refused)) {
        return refused;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const Dormer* current = floor == nullptr ? nullptr : findDormer(*floor, options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no dormer " + options.id + "."));
        }
        Dormer values = *current;
        applyOptions(options, values);
        Answer failed;
        if (!runCommand(command, document, std::make_unique<SetDormerCommand>(options.id, values), failed)) {
            return failed;
        }
        return success(command, dormerEntryById(document.plan(), options.id));
    });
}

// Removes a dormer, so the main roof is whole again there.
Answer dormerRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "dormer remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveDormerCommand>(options.id); },
        [&](const Plan&, const RemoveDormerCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the dormers of one floor or of every floor.
Answer dormerList(const RunContext& context, const ListOptions& options) {
    const std::string command = "dormer list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Plan& plan = document.plan();
    if (!options.floor.empty() && findFloor(plan, options.floor) == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no floor " + options.floor + "."));
    }
    Json dormers = Json::array();
    int problems = 0;
    for (const Floor& floor : plan.floors) {
        if (!options.floor.empty() && floor.id != options.floor) {
            continue;
        }
        for (const Dormer& dormer : floor.dormers) {
            Json entry = dormerEntry(plan, floor, dormer);
            if (!entry.at("fits").get<bool>()) {
                ++problems;
            }
            dormers.push_back(std::move(entry));
        }
    }
    Json result = Json::object();
    result["dormers"] = std::move(dormers);
    result["problems"] = problems;
    return success(command, std::move(result));
}

// The options dormer add and dormer set share.
void addEditOptions(CLI::App& sub, EditOptions& options) {
    addProjectOption(sub, options.project);
    addLibraryOption(sub, options.library);
    sub.add_option("--kind", options.kind, "The dormer's own roof. Default: gable.")->type_name("gable|shed");
    sub.add_option("--width", options.width, "Width across the front, 0.5 to 6 metres. Default: 1.6.")
        ->type_name("metres");
    sub.add_option("--depth", options.depth, "How far it reaches back into the roof, 0.5 to 6 metres. Default: 1.5.")
        ->type_name("metres");
    sub.add_option("--pitch", options.pitch, "Slope of its own roof, 5 to 75 degrees. Default: 30.")
        ->type_name("degrees");
    sub.add_option("--window-width", options.windowWidth, "Window width, 0.2 metres up to the width. Default: 0.9.")
        ->type_name("metres");
    sub.add_option("--window-height", options.windowHeight, "Window height, 0.2 metres or more. Default: 1.")
        ->type_name("metres");
    sub.add_option("--window-sill", options.windowSill, "Window sill above the dormer's foot, metres. Default: 0.2.")
        ->type_name("metres");
    sub.add_option("--material", options.material, "Material id for the front and cheeks, or none.")->type_name("id");
    sub.add_option("--roof-material", options.roofMaterial, "Material id for its own roof, or none.")
        ->type_name("id");
}

}

std::vector<CommandSpec> dormerCommands() {
    CommandSpec add;
    add.words = {"dormer", "add"};
    add.description = "Add a dormer with a window to a pitched roof. Its front stands at the point given.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        sub.add_option("--floor", options->floor, "Floor whose roof takes the dormer. Default: the first floor.")
            ->type_name("id");
        sub.add_option("--x", options->x, "Middle of the dormer's front on the plan, metres.")
            ->type_name("metres")
            ->required();
        sub.add_option("--y", options->y, "Middle of the dormer's front on the plan, metres.")
            ->type_name("metres")
            ->required();
        addEditOptions(sub, *options);
        return [options](const RunContext& context) { return dormerAdd(context, *options); };
    };
    CommandSpec set;
    set.words = {"dormer", "set"};
    set.description = "Move a dormer or change its kind, size, window or materials.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        sub.add_option("id", options->id, "Dormer id.")->type_name("id")->required();
        sub.add_option("--x", options->x, "Middle of the dormer's front on the plan, metres.")->type_name("metres");
        sub.add_option("--y", options->y, "Middle of the dormer's front on the plan, metres.")->type_name("metres");
        addEditOptions(sub, *options);
        return [options](const RunContext& context) { return dormerSet(context, *options); };
    };
    CommandSpec remove;
    remove.words = {"dormer", "remove"};
    remove.description = "Remove a dormer.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Dormer id.")->type_name("id")->required();
        return [options](const RunContext& context) { return dormerRemove(context, *options); };
    };
    CommandSpec list;
    list.words = {"dormer", "list"};
    list.description = "List the dormers with where they stand on the roof and whether they fit.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Only the dormers of this floor.")->type_name("id");
        return [options](const RunContext& context) { return dormerList(context, *options); };
    };
    return {add, set, remove, list};
}

}

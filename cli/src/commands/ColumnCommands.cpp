#include "../CatalogCommon.h"
#include "../Common.h"
#include "../PartAssetCommon.h"

#include <plynth/core/Columns.h>
#include <plynth/core/commands/ColumnCommands.h>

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
    std::optional<double> x;
    std::optional<double> y;
    std::string shape;
    std::optional<double> width;
    std::string topWidth; // a number in metres, or none
    std::string height;   // a number in metres, or none for the floor's ceiling height
    std::optional<double> base;
    std::optional<double> capital;
    std::optional<double> rotation;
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

// Reads a value that is a number in metres or none. False when it is neither.
bool parseOptional(const std::string& text, std::optional<double>& value) {
    if (text == "none") {
        value.reset();
        return true;
    }
    try {
        std::size_t used = 0;
        const double number = std::stod(text, &used);
        if (used != text.size()) {
            return false;
        }
        value = number;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// The column entry: its values, the height it is built to and the build problems about it.
Json columnEntry(const Project& project, const Floor& floor, const Column& column) {
    Json entry = Json::object();
    entry["id"] = column.id;
    entry["floor"] = floor.id;
    entry["x"] = column.x;
    entry["y"] = column.y;
    entry["shape"] = column.shape;
    entry["width"] = column.width;
    entry["top_width"] = optionalNumber(column.topWidth);
    entry["height"] = optionalNumber(column.height);
    entry["height_used"] = columnHeight(floor, column);
    entry["base"] = column.base;
    entry["capital"] = column.capital;
    entry["rotation"] = column.rotation;
    entry["material"] = column.material ? Json(*column.material) : Json(nullptr);
    entry["asset"] = partAssetJson(column.asset);
    entry["problems"] = partMakerProblems(project, floor, "columns", column.id);
    return entry;
}

// The column entry for an id, read from the changed project.
Json entryFor(const Project& project, const Id& id) {
    const Floor* floor = findFloorContaining(project.plan, id);
    const Column* column = floor == nullptr ? nullptr : findColumn(*floor, id);
    if (column == nullptr) {
        return Json::object();
    }
    return columnEntry(project, *floor, *column);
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

// Says whether any value option was given, for column set.
bool anyValue(const EditOptions& options) {
    return options.x || options.y || !options.shape.empty() || options.width || !options.topWidth.empty() ||
           !options.height.empty() || options.base || options.capital || options.rotation || !options.material.empty() ||
           !options.asset.empty();
}

// Puts the options that were given into a column. False, with failed filled, for a value that cannot be read.
bool applyOptions(const std::string& command, const EditOptions& options, Column& column, Answer& failed) {
    if (options.x) {
        column.x = *options.x;
    }
    if (options.y) {
        column.y = *options.y;
    }
    if (!options.shape.empty()) {
        column.shape = options.shape;
    }
    if (options.width) {
        column.width = *options.width;
    }
    if (!options.topWidth.empty() && !parseOptional(options.topWidth, column.topWidth)) {
        failed = badArguments(command, "bad_arguments", "--top-width is a number in metres, or none.");
        return false;
    }
    if (!options.height.empty() && !parseOptional(options.height, column.height)) {
        failed = badArguments(command, "bad_arguments", "--height is a number in metres, or none.");
        return false;
    }
    if (options.base) {
        column.base = *options.base;
    }
    if (options.capital) {
        column.capital = *options.capital;
    }
    if (options.rotation) {
        column.rotation = *options.rotation;
    }
    if (options.material == "none") {
        column.material.reset();
    } else if (!options.material.empty()) {
        column.material = options.material;
    }
    return true;
}

// Adds a column at a position. Options left out take the column defaults.
Answer columnAdd(const RunContext& context, const EditOptions& options) {
    const std::string command = "column add";
    if (!options.x || !options.y) {
        return badArguments(command, "bad_arguments", "Give --x and --y, the place of the column on the plan in metres.");
    }
    Column column;
    Answer failed;
    PartAssetChoice asset;
    if (!applyOptions(command, options, column, failed) || !checkMaterial(command, context, options, failed) ||
        !choosePartAsset(command, context, options.library, "--asset", options.asset, asset, failed)) {
        return failed;
    }
    putPartAsset(column.asset, asset);
    return editProject(command, context, options.project, [&](Document& document) {
        Answer refused;
        const Floor* floor = resolveFloor(command, document.plan(), options.floor, refused);
        if (floor == nullptr) {
            return refused;
        }
        auto added = std::make_unique<AddColumnCommand>(floor->id, column);
        const AddColumnCommand* raw = added.get();
        if (!runCommand(command, document, std::move(added), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), raw->newColumnId()));
    });
}

// Changes the values of a column as one step. What is left out stays.
Answer columnSet(const RunContext& context, const EditOptions& options) {
    const std::string command = "column set";
    if (!anyValue(options)) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --x, --y, --shape, --width, --top-width, --height, --base, --capital, "
                            "--rotation, --material and --asset.");
    }
    Answer failed;
    Column probe;
    PartAssetChoice asset;
    if (!applyOptions(command, options, probe, failed) || !checkMaterial(command, context, options, failed) ||
        !choosePartAsset(command, context, options.library, "--asset", options.asset, asset, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const Column* current = floor == nullptr ? nullptr : findColumn(*floor, options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no column " + options.id + "."));
        }
        Column values = *current;
        putPartAsset(values.asset, asset);
        Answer refused;
        if (!applyOptions(command, options, values, refused) ||
            !runCommand(command, document, std::make_unique<SetColumnCommand>(options.id, values), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), options.id));
    });
}

// Removes a column.
Answer columnRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "column remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveColumnCommand>(options.id); },
        [&](const Plan&, const RemoveColumnCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the columns of every floor, or of one floor with --floor, and the shapes a column may have.
Answer columnList(const RunContext& context, const ListOptions& options) {
    const std::string command = "column list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Plan& plan = document.plan();
    if (!options.floor.empty() && findFloor(plan, options.floor) == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no floor " + options.floor + "."));
    }
    Json columns = Json::array();
    for (const Floor& floor : plan.floors) {
        if (!options.floor.empty() && floor.id != options.floor) {
            continue;
        }
        for (const Column& column : floor.columns) {
            columns.push_back(columnEntry(document.project(), floor, column));
        }
    }
    Json shapes = Json::array();
    for (const ColumnShape* shape : allColumnShapes()) {
        Json item = Json::object();
        item["id"] = std::string(shape->id());
        item["name"] = std::string(shape->name());
        shapes.push_back(std::move(item));
    }
    Json result = Json::object();
    result["columns"] = std::move(columns);
    result["shapes"] = std::move(shapes);
    return success(command, std::move(result));
}

// Adds the value options that column add and column set share.
void addValueOptions(CLI::App& sub, EditOptions& options, bool adding) {
    auto* x = sub.add_option("--x", options.x, "Place on the plan, east to west, metres.")->type_name("metres");
    auto* y = sub.add_option("--y", options.y, "Place on the plan, north to south, metres.")->type_name("metres");
    if (adding) {
        x->required();
        y->required();
    }
    sub.add_option("--shape", options.shape,
                   adding ? "Column shape: round, square, tapered or octagon. See column list. Default: round."
                          : "Column shape. See column list.")
        ->type_name("id");
    sub.add_option("--width", options.width,
                   adding ? "Diameter or side at the foot, 0.05 to 2 metres. Default: 0.3."
                          : "Diameter or side at the foot, 0.05 to 2 metres.")
        ->type_name("metres");
    sub.add_option("--top-width", options.topWidth, "Width at the top for a column that narrows, or none for the shape's own.")
        ->type_name("metres|none");
    sub.add_option("--height", options.height, "Height of the column, or none for the floor's ceiling height.")
        ->type_name("metres|none");
    sub.add_option("--base", options.base,
                   adding ? "Height of a square plinth block at the foot, 0 for none. Default: 0."
                          : "Height of a square plinth block at the foot, 0 for none.")
        ->type_name("metres");
    sub.add_option("--capital", options.capital,
                   adding ? "Height of a square capital block at the top, 0 for none. Default: 0."
                          : "Height of a square capital block at the top, 0 for none.")
        ->type_name("metres");
    sub.add_option("--rotation", options.rotation, "Turn of the column, degrees.")->type_name("degrees");
    sub.add_option("--material", options.material, "Material id, or none for the project's outside wall default.")
        ->type_name("id");
    addPartAssetOption(sub, "--asset", options.asset, "the whole column");
}

}

std::vector<CommandSpec> columnCommands() {
    CommandSpec add;
    add.words = {"column", "add"};
    add.description = "Add a column or post standing on a floor, for a porch, a colonnade, a car park or a canopy. It is "
                      "built from the floor's level up to the ceiling height unless you give a height.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("--floor", options->floor, "Id of the floor. Default: the first floor.")->type_name("id");
        addValueOptions(sub, *options, true);
        return [options](const RunContext& context) { return columnAdd(context, *options); };
    };

    CommandSpec set;
    set.words = {"column", "set"};
    set.description = "Change the place, shape, size or material of a column.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the column.")->type_name("id")->required();
        addValueOptions(sub, *options, false);
        return [options](const RunContext& context) { return columnSet(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"column", "remove"};
    remove.description = "Remove a column.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the column.")->type_name("id")->required();
        return [options](const RunContext& context) { return columnRemove(context, *options); };
    };

    CommandSpec list;
    list.words = {"column", "list"};
    list.description = "List the columns with their values and build problems, and the column shapes.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Only the columns of this floor.")->type_name("id");
        return [options](const RunContext& context) { return columnList(context, *options); };
    };

    return {add, set, remove, list};
}

}

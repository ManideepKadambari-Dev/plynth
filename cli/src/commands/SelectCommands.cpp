#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/PlanObjects.h>
#include <plynth/core/Selection.h>
#include <plynth/core/SurfaceUvs.h>
#include <plynth/core/catalog/ItemAssets.h>
#include <plynth/core/catalog/MaterialInfo.h>
#include <plynth/core/commands/SelectionCommands.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <exception>
#include <optional>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

struct SelectOptions {
    std::string project;
    std::string library;
    std::string kind;
    std::string floor;
    std::string room;
    std::string side;
    std::string type;
    std::string asset;
    std::vector<std::string> ids;
    std::string rect; // x0,y0,x1,y1: only parts wholly inside this rectangle of the floor
    // What select set changes.
    std::optional<double> thickness;
    std::optional<double> height;
    bool clearHeight = false;
    std::optional<double> width;
    std::optional<double> sill;
    std::optional<std::string> toType;
    std::optional<std::string> shape;
    std::optional<std::string> toAsset;
    std::optional<std::string> materialInside;
    std::optional<std::string> materialOutside;
    std::optional<std::string> floorMaterial;
    std::optional<std::string> wallMaterial;
    std::optional<std::string> ceilingMaterial;
    std::optional<std::string> uvOffset;
    std::optional<double> uvRotation;
    std::optional<double> tileSize;
    bool uvReset = false;
    std::optional<std::string> uvSurface;
    bool dryRun = false;
};

// Reads the kind and the filter from the options. Returns false and fills failed when one is wrong.
bool makeFilter(const std::string& command, const SelectOptions& options, PartFilter& filter, Answer& failed) {
    const std::optional<SelectKind> kind = selectKindFromName(options.kind);
    if (!kind) {
        failed = failure(command, fail(ErrorCode::InvalidValue,
                                       "The kind '" + options.kind + "' is unknown. Use wall, opening, item or room."));
        return false;
    }
    filter.kind = *kind;
    if (!options.floor.empty()) {
        filter.floor = options.floor;
    }
    if (!options.room.empty()) {
        filter.room = options.room;
    }
    if (!options.side.empty()) {
        filter.side = compassFromName(options.side);
        if (!filter.side) {
            failed = failure(command, fail(ErrorCode::InvalidValue,
                                           "The side '" + options.side + "' is unknown. Use north, north_east, east, south_east, "
                                                                          "south, south_west, west or north_west."));
            return false;
        }
    }
    if (!options.type.empty()) {
        filter.type = options.type;
    }
    if (!options.asset.empty()) {
        filter.asset = options.asset;
    }
    filter.ids = options.ids;
    return true;
}

// Reads four numbers separated by commas. False for anything else.
bool parseRect(const std::string& text, std::array<double, 4>& out) {
    std::size_t start = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const std::size_t end = i == 3 ? text.size() : text.find(',', start);
        if (end == std::string::npos || end == start) {
            return false;
        }
        try {
            std::size_t used = 0;
            const std::string part = text.substr(start, end - start);
            out[i] = std::stod(part, &used);
            if (used != part.size() || !std::isfinite(out[i])) {
                return false;
            }
        } catch (const std::exception&) {
            return false;
        }
        start = end + 1;
    }
    return true;
}

// With --rect: limits the filter to the parts of its kind that lie wholly inside the rectangle on the floor, together
// with any --id. None is set when nothing is left, so no part is selected (an empty id list would mean every part).
bool applyRect(const std::string& command, const SelectOptions& options, const Plan& plan, PartFilter& filter, bool& none,
               Answer& failed) {
    none = false;
    if (options.rect.empty()) {
        return true;
    }
    std::array<double, 4> numbers{};
    if (!parseRect(options.rect, numbers)) {
        failed = badArguments(command, "bad_arguments",
                              "The rectangle \"" + options.rect + "\" is not four numbers such as 0,0,6,4 (x0,y0,x1,y1 in metres).");
        return false;
    }
    const Floor* floor = resolveFloor(command, plan, options.floor, failed);
    if (floor == nullptr) {
        return false;
    }
    ObjectKind objectKind = ObjectKind::Wall;
    switch (filter.kind) {
    case SelectKind::Wall: objectKind = ObjectKind::Wall; break;
    case SelectKind::Opening: objectKind = ObjectKind::Opening; break;
    case SelectKind::Item: objectKind = ObjectKind::Item; break;
    case SelectKind::Room: objectKind = ObjectKind::Room; break;
    }
    std::vector<Id> ids;
    for (const ObjectRef& object : objectsInRect(plan, floor->id, PlanRect{{numbers[0], numbers[1]}, {numbers[2], numbers[3]}})) {
        if (object.kind != objectKind) {
            continue;
        }
        if (!options.ids.empty() && std::find(options.ids.begin(), options.ids.end(), object.id) == options.ids.end()) {
            continue;
        }
        ids.push_back(object.id);
    }
    filter.floor = floor->id;
    filter.ids = ids;
    none = ids.empty();
    return true;
}

// The change the set options describe.
PartChange makeChange(const SelectOptions& options) {
    PartChange change;
    change.thickness = options.thickness;
    change.height = options.height;
    change.clearHeight = options.clearHeight;
    change.width = options.width;
    change.sill = options.sill;
    change.type = options.toType;
    change.shape = options.shape;
    change.asset = options.toAsset;
    change.materialInside = options.materialInside;
    change.materialOutside = options.materialOutside;
    change.floorMaterial = options.floorMaterial;
    change.wallMaterial = options.wallMaterial;
    change.ceilingMaterial = options.ceilingMaterial;
    change.uvRotation = options.uvRotation;
    change.uvTileSize = options.tileSize;
    change.uvReset = options.uvReset;
    change.uvSurface = options.uvSurface;
    return change;
}

// A number as JSON, or null.
Json number(const std::optional<double>& value) {
    return value ? Json(*value) : Json(nullptr);
}

// The compass side nearest a bearing, as a name.
std::string nearestSide(double bearing) {
    const int index = static_cast<int>(std::lround(bearing / 45.0)) % 8;
    return std::string(compassName(static_cast<Compass>(index)));
}

// Adds the texture placements of the named surfaces to an answer entry, only when one of them has one.
void addPlacements(Json& entry, const Plan& plan, const std::vector<std::string>& slots) {
    Json list = Json::array();
    for (const std::string& slot : slots) {
        if (const SurfaceUv* uv = findSurfaceUv(plan, slot)) {
            Json placement = Json::object();
            placement["slot"] = uv->slot;
            placement["offset"] = Json::array({uv->offsetU, uv->offsetV});
            placement["rotation"] = uv->rotation;
            placement["tile_size"] = number(uv->tileSize);
            list.push_back(std::move(placement));
        }
    }
    if (!list.empty()) {
        entry["surface_uvs"] = std::move(list);
    }
}

// What one part looks like in an answer.
Json partEntry(const Project& project, SelectKind kind, const PartRef& ref) {
    const Floor* floor = findFloor(project.plan, ref.floor);
    Json entry = Json::object();
    entry["id"] = ref.id;
    entry["floor"] = ref.floor;
    if (floor == nullptr) {
        return entry;
    }
    switch (kind) {
    case SelectKind::Wall: {
        const Wall* wall = findWall(*floor, ref.id);
        if (wall == nullptr) {
            break;
        }
        const std::optional<double> bearing = wallOutwardBearing(*floor, *wall, project.settings.lighting.sun.north);
        entry["thickness"] = wall->thickness;
        entry["height"] = number(wall->height);
        entry["material_inside"] = wall->materialInside ? Json(*wall->materialInside) : Json(nullptr);
        entry["material_outside"] = wall->materialOutside ? Json(*wall->materialOutside) : Json(nullptr);
        entry["bearing"] = number(bearing);
        entry["side"] = bearing ? Json(nearestSide(*bearing)) : Json(nullptr);
        addPlacements(entry, project.plan, {wallSideSlot(wall->id, WallSide::Left), wallSideSlot(wall->id, WallSide::Right)});
        break;
    }
    case SelectKind::Opening: {
        const Opening* opening = findOpening(*floor, ref.id);
        if (opening == nullptr) {
            break;
        }
        const Wall* wall = findWall(*floor, opening->wall);
        const std::optional<double> bearing =
            wall == nullptr ? std::nullopt : wallOutwardBearing(*floor, *wall, project.settings.lighting.sun.north);
        entry["wall"] = opening->wall;
        entry["type"] = std::string(openingTypeName(opening->type));
        entry["shape"] = opening->shape;
        entry["width"] = opening->width;
        entry["height"] = opening->height;
        entry["sill"] = opening->sill;
        entry["asset"] = opening->frame ? Json(*opening->frame) : Json(nullptr);
        entry["bearing"] = number(bearing);
        entry["side"] = bearing ? Json(nearestSide(*bearing)) : Json(nullptr);
        break;
    }
    case SelectKind::Item: {
        const Item* item = findItem(*floor, ref.id);
        if (item == nullptr) {
            break;
        }
        entry["asset"] = item->asset;
        entry["room"] = item->room ? Json(*item->room) : Json(nullptr);
        entry["x"] = item->x;
        entry["y"] = item->y;
        break;
    }
    case SelectKind::Room: {
        const Room* room = findRoom(*floor, ref.id);
        if (room == nullptr) {
            break;
        }
        entry["type"] = room->type ? Json(*room->type) : Json(nullptr);
        entry["floor_material"] = room->floorMaterial ? Json(*room->floorMaterial) : Json(nullptr);
        entry["wall_material"] = room->wallMaterial ? Json(*room->wallMaterial) : Json(nullptr);
        entry["ceiling_material"] = room->ceilingMaterial ? Json(*room->ceilingMaterial) : Json(nullptr);
        addPlacements(entry, project.plan, {roomFloorSlot(room->id), roomCeilingSlot(room->id)});
        break;
    }
    }
    return entry;
}

// The list of selected parts as an answer result.
Json selectionResult(const Project& project, SelectKind kind, const std::vector<PartRef>& parts) {
    Json list = Json::array();
    for (const PartRef& ref : parts) {
        list.push_back(partEntry(project, kind, ref));
    }
    Json result = Json::object();
    result["kind"] = std::string(selectKindName(kind));
    result["north"] = project.settings.lighting.sun.north;
    result["count"] = static_cast<int>(parts.size());
    result["parts"] = std::move(list);
    return result;
}

// Lists the parts a rule selects.
Answer selectList(const RunContext& context, const SelectOptions& options) {
    const std::string command = "select list";
    PartFilter filter;
    Answer failed;
    if (!makeFilter(command, options, filter, failed)) {
        return failed;
    }
    Document document;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    bool none = false;
    if (!applyRect(command, options, document.plan(), filter, none, failed)) {
        return failed;
    }
    if (none) {
        return success(command, selectionResult(document.project(), filter.kind, {}));
    }
    const PartSelection selection = selectParts(document.project(), filter);
    if (!selection.status.ok()) {
        return failure(command, selection.status);
    }
    return success(command, selectionResult(document.project(), filter.kind, selection.parts));
}

// Checks every material the change names against the materials catalog and the asset against the assets
// catalog, and fills in the asset's size for items. Returns false and fills failed when one is refused.
bool checkLibraryValues(const std::string& command, const RunContext& context, const SelectOptions& options, SelectKind kind,
                        PartChange& change, Answer& failed) {
    std::vector<std::string> materials;
    for (const std::optional<std::string>* value : {&change.materialInside, &change.materialOutside, &change.floorMaterial,
                                                    &change.wallMaterial, &change.ceilingMaterial}) {
        if (value->has_value() && !(*value)->empty()) {
            materials.push_back(**value);
        }
    }
    if (!materials.empty()) {
        OpenedMaterialCatalog opened;
        if (!openMaterialCatalog(command, context, options.library, opened, failed)) {
            return false;
        }
        for (const std::string& id : materials) {
            if (!checkIdArgument(command, id, failed)) {
                return false;
            }
            const MaterialForUse usable = materialForUse(*opened.catalog, id);
            if (!usable.status.ok()) {
                failed = failure(command, usable.status);
                return false;
            }
        }
    }
    if (change.asset && !change.asset->empty()) {
        if (!checkIdArgument(command, *change.asset, failed)) {
            return false;
        }
        OpenedCatalog opened;
        if (!openCatalog(command, context, options.library, opened, failed)) {
            return false;
        }
        const ItemAsset asset = itemAssetFor(*opened.catalog, *change.asset);
        if (!asset.status.ok()) {
            failed = failure(command, asset.status);
            return false;
        }
        if (kind == SelectKind::Item) {
            change.assetSize = asset.size;
        }
    }
    return true;
}

// Changes every part a rule selects, as one undo step.
Answer selectSet(const RunContext& context, const SelectOptions& options) {
    const std::string command = "select set";
    PartFilter filter;
    Answer failed;
    if (!makeFilter(command, options, filter, failed)) {
        return failed;
    }
    PartChange change = makeChange(options);
    if (options.uvOffset) {
        std::array<double, 2> offset{0.0, 0.0};
        if (const Status parsed = parseUvOffset(*options.uvOffset, offset); !parsed.ok()) {
            return failure(command, parsed);
        }
        change.uvOffset = offset;
    }
    for (const std::optional<double>* value : {&change.thickness, &change.height, &change.width, &change.sill}) {
        if (value->has_value() && !std::isfinite(**value)) {
            return failure(command, fail(ErrorCode::InvalidValue, "The sizes must be finite numbers."));
        }
    }
    if (const Status checked = checkPartChange(filter.kind, change); !checked.ok()) {
        return badArguments(command, "bad_arguments", checked.message);
    }
    if (!checkLibraryValues(command, context, options, filter.kind, change, failed)) {
        return failed;
    }
    const auto run = [&](Document& document, bool apply) {
        PartFilter local = filter;
        bool none = false;
        Answer badRect;
        if (!applyRect(command, options, document.plan(), local, none, badRect)) {
            return badRect;
        }
        if (none) {
            return failure(command, fail(ErrorCode::NotFound, "No " + std::string(selectKindName(filter.kind)) + " matches the rule."));
        }
        const PartSelection selection = selectParts(document.project(), local);
        if (!selection.status.ok()) {
            return failure(command, selection.status);
        }
        if (selection.parts.empty()) {
            return failure(command, fail(ErrorCode::NotFound, "No " + std::string(selectKindName(filter.kind)) + " matches the rule."));
        }
        if (apply) {
            Answer refused;
            if (!runCommand(command, document, std::make_unique<BulkChangeCommand>(filter.kind, selection.parts, change), refused)) {
                return refused;
            }
        }
        Json result = selectionResult(document.project(), filter.kind, selection.parts);
        result["changed"] = apply;
        return success(command, std::move(result));
    };
    if (options.dryRun) {
        Document document;
        if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
            return failed;
        }
        return run(document, false);
    }
    return editProject(command, context, options.project, [&](Document& document) { return run(document, true); });
}

// Adds the options that choose the parts.
void addFilterOptions(CLI::App& sub, SelectOptions& options) {
    addProjectOption(sub, options.project);
    sub.add_option("--kind", options.kind, "What to select: wall, opening, item or room.")
        ->type_name("kind")
        ->required();
    sub.add_option("--floor", options.floor, "Only parts of this floor.")->type_name("id");
    sub.add_option("--room", options.room, "Only walls and openings of this room, items standing in it, or the room itself.")
        ->type_name("id");
    sub.add_option("--side", options.side,
                   "Walls and openings on this side of the house by compass, using the project's north (see project "
                   "lighting): north, north_east, east, south_east, south, south_west, west or north_west.")
        ->type_name("side");
    sub.add_option("--type", options.type, "Openings: door, window or plain. Rooms: the room type.")->type_name("type");
    sub.add_option("--asset", options.asset, "Items: the asset id. Openings: the asset id of the door or window.")->type_name("id");
    sub.add_option("--id", options.ids, "Only these parts. Repeat it for more.")->type_name("id");
    sub.add_option("--rect", options.rect,
                   "Only parts of the --floor (default: the first floor) that lie wholly inside this rectangle in metres: "
                   "x0,y0,x1,y1 (write --rect=-1,-1,6,4 when it starts with a minus).")
        ->type_name("x0,y0,x1,y1");
}

}

std::vector<CommandSpec> selectCommands() {
    CommandSpec list;
    list.words = {"select", "list"};
    list.description = "List the walls, openings, items or rooms that match a rule: floor, room, side of the house by "
                       "compass, type or asset.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SelectOptions>();
        addFilterOptions(sub, *options);
        return [options](const RunContext& context) { return selectList(context, *options); };
    };

    CommandSpec set;
    set.words = {"select", "set"};
    set.description = "Change every wall, opening, item or room that matches a rule in one undo step: type, size, material, "
                      "asset or texture placement.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SelectOptions>();
        addFilterOptions(sub, *options);
        addLibraryOption(sub, options->library);
        sub.add_option("--thickness", options->thickness, "Walls: thickness in metres.")->type_name("metres");
        sub.add_option("--height", options->height, "Walls: height in metres. Openings: height in metres.")->type_name("metres");
        sub.add_flag("--clear-height", options->clearHeight, "Walls: back to the floor's ceiling height.");
        sub.add_option("--width", options->width, "Openings: width in metres.")->type_name("metres");
        sub.add_option("--sill", options->sill, "Openings: height of the bottom above the floor, metres.")->type_name("metres");
        sub.add_option("--to-type", options->toType, "Openings: door, window or plain. Rooms: the room type. Empty clears a room type.")
            ->type_name("type");
        sub.add_option("--shape", options->shape, "Openings: the opening shape, for example rectangle or round_arch.")->type_name("id");
        sub.add_option("--to-asset", options->toAsset,
                       "Items: swap to this asset. Openings: the door or window asset. Empty clears an opening's asset.")
            ->type_name("id");
        sub.add_option("--material-inside", options->materialInside, "Walls: inside material. Empty clears it.")->type_name("id");
        sub.add_option("--material-outside", options->materialOutside, "Walls: outside material. Empty clears it.")->type_name("id");
        sub.add_option("--floor-material", options->floorMaterial, "Rooms: floor material. Empty clears it.")->type_name("id");
        sub.add_option("--wall-material", options->wallMaterial, "Rooms: wall material. Empty clears it.")->type_name("id");
        sub.add_option("--ceiling-material", options->ceilingMaterial, "Rooms: ceiling material. Empty clears it.")->type_name("id");
        sub.add_option("--uv-offset", options->uvOffset,
                       "Walls and rooms: move the texture on their surfaces by these metres along U and V, such as "
                       "0.25,-0.5 (write --uv-offset=-0.25,0.5 when it starts with a minus).")
            ->type_name("u,v");
        sub.add_option("--uv-rotation", options->uvRotation,
                       "Walls and rooms: turn the texture on their surfaces counter clockwise, -360 to 360 degrees.")
            ->type_name("degrees");
        sub.add_option("--tile-size", options->tileSize,
                       "Walls and rooms: metres per texture repeat on their surfaces, 0.01 to 100. 0 gives back the "
                       "material's.")
            ->type_name("metres");
        sub.add_flag("--uv-reset", options->uvReset, "Walls and rooms: take the texture placement of their surfaces off.");
        sub.add_option("--uv-surface", options->uvSurface,
                       "Which surfaces the texture options change: left or right for walls, floor or ceiling for rooms. "
                       "Default: both.")
            ->type_name("surface");
        sub.add_flag("--dry-run", options->dryRun, "Only list what would change. Nothing is changed or saved.");
        return [options](const RunContext& context) { return selectSet(context, *options); };
    };

    return {list, set};
}

}

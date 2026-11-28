#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/Facade.h>
#include <plynth/core/Geometry.h>
#include <plynth/core/Rooms.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/catalog/MaterialCatalog.h>
#include <plynth/core/commands/FacadeCommands.h>

#include <memory>
#include <optional>
#include <string>

namespace plynth::cli {

namespace {

struct AddOptions {
    std::string project;
    std::string library;
    std::string wall;
    std::string side;
    std::optional<double> from;
    std::optional<double> to;
    std::optional<double> bottom;
    std::optional<double> top;
    std::optional<double> depth;
    std::string material;
};

struct SetOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string side;
    std::optional<double> from;
    std::optional<double> to;
    std::optional<double> bottom;
    std::optional<double> top;
    std::optional<double> depth;
    std::string material;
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

// The room each face of a wall looks into, found just past the face at the middle of the wall. Empty for none.
struct FaceRooms {
    Id left;
    Id right;
};

// Finds the room on each side of a wall.
FaceRooms faceRooms(const Floor& floor, const Wall& wall) {
    const WallCurve curve = wallCurve(floor, wall);
    const double middle = wallLength(floor, wall) / 2.0;
    const Vec2 centre = pointAlong(curve, middle);
    const Vec2 right = rightOf(tangentAlong(curve, middle));
    const double reach = wall.thickness / 2.0 + kBuildFaceProbe;
    FaceRooms rooms;
    rooms.right = roomAt(floor, {centre.x + right.x * reach, centre.y + right.y * reach});
    rooms.left = roomAt(floor, {centre.x - right.x * reach, centre.y - right.y * reach});
    return rooms;
}

// The face a --side value names: left or right as given, or the one face that looks into a room (inside) or
// into none (outside). Empty, with failed filled, when inside or outside does not pick exactly one face.
std::optional<WallSide> resolveSide(const std::string& command, const Floor& floor, const Wall& wall,
                                    const std::string& name, Answer& failed) {
    if (const std::optional<WallSide> side = wallSideFromName(name)) {
        return side;
    }
    const FaceRooms rooms = faceRooms(floor, wall);
    const bool leftInside = !rooms.left.empty();
    const bool rightInside = !rooms.right.empty();
    if (leftInside == rightInside) {
        const std::string both = leftInside ? "Both faces of wall " + wall.id + " look into a room"
                                            : "No face of wall " + wall.id + " looks into a room";
        failed = failure(command, fail(ErrorCode::InvalidValue,
                                       both + ", so --side " + name + " does not pick one. Use --side left or right."));
        return std::nullopt;
    }
    const bool wantInside = name == "inside";
    return (leftInside == wantInside) ? WallSide::Left : WallSide::Right;
}

// The cladding entry: its wall and face, whether that face looks into a room, its box on the face, depth and
// material.
Json claddingEntry(const Floor& floor, const Wall& wall, const CladdingZone& zone) {
    const FaceRooms rooms = faceRooms(floor, wall);
    const Id& room = zone.side == WallSide::Left ? rooms.left : rooms.right;
    Json entry = Json::object();
    entry["id"] = zone.id;
    entry["floor"] = floor.id;
    entry["wall"] = wall.id;
    entry["side"] = std::string(wallSideName(zone.side));
    entry["faces"] = room.empty() ? "outside" : "inside";
    if (room.empty()) {
        entry["room"] = nullptr;
    } else {
        entry["room"] = room;
    }
    entry["start"] = zone.start;
    entry["end"] = zone.end;
    entry["bottom"] = zone.bottom;
    entry["top"] = zone.top;
    entry["depth"] = zone.depth;
    entry["material"] = zone.material;
    return entry;
}

// The answer for a changed zone: its entry, and the cladding_outside_wall warning the build will give when the zone
// reaches past its wall and is cut to fit or left out.
Answer zoneAnswer(const std::string& command, const Plan& plan, const Id& id) {
    const Floor* floor = findFloorContaining(plan, id);
    const Wall* wall = nullptr;
    const CladdingZone* zone = findCladding(*floor, id, &wall);
    Answer answer = success(command, claddingEntry(*floor, *wall, *zone));
    const CladdingFaces made = claddingFaces(*floor, *wall, *zone, 0.0);
    if (made.cut) {
        answer.warnings.push_back(
            {"cladding_outside_wall", made.faces.empty()
                                          ? "Cladding " + zone->id + " lies off wall " + wall->id + ", so it is left out."
                                          : "Cladding " + zone->id + " reaches past the end or top of wall " + wall->id +
                                                ", so it is cut to fit."});
    }
    return answer;
}

// Checks that a material named on the command line is a plain id and can be used from the library. Fills failed
// when it cannot.
bool checkMaterial(const std::string& command, const RunContext& context, const std::string& library,
                   const std::string& material, Answer& failed) {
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

// Adds a cladding zone to one face of a wall. Left out, it covers the whole face.
Answer claddingAdd(const RunContext& context, const AddOptions& options) {
    const std::string command = "cladding add";
    return editProject(command, context, options.project, [&](Document& document) {
        Answer failed;
        const Floor* floor = findFloorContaining(document.plan(), options.wall);
        const Wall* wall = floor == nullptr ? nullptr : findWall(*floor, options.wall);
        if (wall == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no wall " + options.wall + "."));
        }
        const std::optional<WallSide> side = resolveSide(command, *floor, *wall, options.side, failed);
        if (!side) {
            return failed;
        }
        if (!checkMaterial(command, context, options.library, options.material, failed)) {
            return failed;
        }
        CladdingZone zone;
        zone.side = *side;
        zone.start = options.from.value_or(0.0);
        zone.end = options.to.value_or(wallLength(*floor, *wall));
        zone.bottom = options.bottom.value_or(0.0);
        zone.top = options.top.value_or(wallHeight(*floor, *wall));
        zone.depth = options.depth.value_or(kDefaultCladdingDepth);
        zone.material = options.material;
        auto added = std::make_unique<AddCladdingCommand>(options.wall, zone);
        const AddCladdingCommand* raw = added.get();
        if (!runCommand(command, document, std::move(added), failed)) {
            return failed;
        }
        return zoneAnswer(command, document.plan(), raw->newCladdingId());
    });
}

// Changes the face, box, depth or material of a cladding zone, as one step. What is left out stays.
Answer claddingSet(const RunContext& context, const SetOptions& options) {
    const std::string command = "cladding set";
    if (options.side.empty() && !options.from && !options.to && !options.bottom && !options.top && !options.depth &&
        options.material.empty()) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --side, --from, --to, --bottom, --top, --depth and --material.");
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer failed;
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const Wall* wall = nullptr;
        const CladdingZone* current = floor == nullptr ? nullptr : findCladding(*floor, options.id, &wall);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no cladding zone " + options.id + "."));
        }
        CladdingZone values = *current;
        if (!options.side.empty()) {
            const std::optional<WallSide> side = resolveSide(command, *floor, *wall, options.side, failed);
            if (!side) {
                return failed;
            }
            values.side = *side;
        }
        if (!options.material.empty()) {
            if (!checkMaterial(command, context, options.library, options.material, failed)) {
                return failed;
            }
            values.material = options.material;
        }
        values.start = options.from.value_or(values.start);
        values.end = options.to.value_or(values.end);
        values.bottom = options.bottom.value_or(values.bottom);
        values.top = options.top.value_or(values.top);
        values.depth = options.depth.value_or(values.depth);
        if (!runCommand(command, document, std::make_unique<SetCladdingCommand>(options.id, values), failed)) {
            return failed;
        }
        return zoneAnswer(command, document.plan(), options.id);
    });
}

// Removes a cladding zone. The wall face under it keeps its own material.
Answer claddingRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "cladding remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveCladdingCommand>(options.id); },
        [&](const Plan&, const RemoveCladdingCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the cladding zones of a floor, optionally those of one wall, in wall order.
Answer claddingList(const RunContext& context, const ListOptions& options) {
    const std::string command = "cladding list";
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
    Json zones = Json::array();
    for (const Wall& wall : floor->walls) {
        if (!options.wall.empty() && wall.id != options.wall) {
            continue;
        }
        for (const CladdingZone& zone : wall.cladding) {
            zones.push_back(claddingEntry(*floor, wall, zone));
        }
    }
    Json result = Json::object();
    result["floor"] = floor->id;
    result["cladding"] = std::move(zones);
    return success(command, std::move(result));
}

// Adds the options for the face, box and depth of a zone, shared by add and set. adding gives the defaults.
void addZoneOptions(CLI::App& sub, bool adding, std::string& side, std::optional<double>& from,
                    std::optional<double>& to, std::optional<double>& bottom, std::optional<double>& top,
                    std::optional<double>& depth) {
    const auto withDefault = [adding](const std::string& text, const std::string& fallback) {
        return adding ? text + " Default: " + fallback + "." : text;
    };
    CLI::Option* sideOption =
        sub.add_option("--side", side,
                       "The face: left or right of the wall, or inside (the face looking into a room) or outside "
                       "(the face looking into none).")
            ->type_name("inside|outside|left|right")
            ->check(CLI::IsMember({"inside", "outside", "left", "right"}));
    if (adding) {
        sideOption->required();
    }
    sub.add_option("--from", from, withDefault("Where it starts along the wall from its first point, in metres.", "0"))
        ->type_name("metres");
    sub.add_option("--to", to,
                   withDefault("Where it ends along the wall from its first point, in metres.", "the wall's length"))
        ->type_name("metres");
    sub.add_option("--bottom", bottom, withDefault("Height of its bottom above the floor, in metres.", "0"))
        ->type_name("metres");
    sub.add_option("--top", top, withDefault("Height of its top above the floor, in metres.", "the wall's height"))
        ->type_name("metres");
    sub.add_option("--depth", depth,
                   withDefault("How far it stands out from the face, in metres, from 0.005 to 0.2.", "0.02"))
        ->type_name("metres");
}

}

std::vector<CommandSpec> claddingCommands() {
    CommandSpec add;
    add.words = {"cladding", "add"};
    add.description = "Cover part of one face of a wall with its own material, such as wood battens or stone. Louvers "
                      "and fins are not cladding: place the louvers generator with 'place --generator louvers'.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<AddOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--wall", options->wall, "Id of the wall.")->type_name("id")->required();
        addZoneOptions(sub, true, options->side, options->from, options->to, options->bottom, options->top,
                       options->depth);
        sub.add_option("--material", options->material, "Material id from the library.")->type_name("id")->required();
        addLibraryOption(sub, options->library);
        return [options](const RunContext& context) { return claddingAdd(context, *options); };
    };

    CommandSpec set;
    set.words = {"cladding", "set"};
    set.description = "Change the face, size, place, depth or material of a cladding zone.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SetOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the cladding zone.")->type_name("id")->required();
        addZoneOptions(sub, false, options->side, options->from, options->to, options->bottom, options->top,
                       options->depth);
        sub.add_option("--material", options->material, "Material id from the library.")->type_name("id");
        addLibraryOption(sub, options->library);
        return [options](const RunContext& context) { return claddingSet(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"cladding", "remove"};
    remove.description = "Remove a cladding zone.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the cladding zone.")->type_name("id")->required();
        return [options](const RunContext& context) { return claddingRemove(context, *options); };
    };

    CommandSpec list;
    list.words = {"cladding", "list"};
    list.description = "List the cladding zones of a floor.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Floor id. Default: the first floor.")->type_name("id");
        sub.add_option("--wall", options->wall, "Only the zones of this wall.")->type_name("id");
        return [options](const RunContext& context) { return claddingList(context, *options); };
    };

    return {add, set, remove, list};
}

}

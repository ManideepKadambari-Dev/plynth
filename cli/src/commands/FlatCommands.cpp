#include "../Common.h"

#include <plynth/core/Flats.h>
#include <plynth/core/commands/FlatCommands.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

struct EditOptions {
    std::string project;
    std::string id;
    std::string floor;
    std::string name;
    std::vector<std::string> rooms;     // add: the rooms; set: replaces the rooms
    std::vector<std::string> addRooms;  // set: rooms to add
    std::vector<std::string> removeRooms; // set: rooms to take out
    std::string frontDoor;
    bool noFrontDoor = false;
};

struct RemoveOptions {
    std::string project;
    std::string id;
};

struct ListOptions {
    std::string project;
    std::string floor;
};

// The flat entry: its values and the plan problems about it.
Json flatEntry(const Plan& plan, const Floor& floor, const Flat& flat) {
    Json entry = Json::object();
    entry["id"] = flat.id;
    entry["floor"] = floor.id;
    entry["name"] = flat.name;
    Json rooms = Json::array();
    for (const Id& room : flat.rooms) {
        rooms.push_back(room);
    }
    entry["rooms"] = std::move(rooms);
    entry["front_door"] = flat.frontDoor ? Json(*flat.frontDoor) : Json(nullptr);
    Json problems = Json::array();
    for (const BuildProblem& problem : flatProblems(plan, floor)) {
        if (problem.object != flat.id) {
            continue;
        }
        Json item = Json::object();
        item["code"] = problem.code;
        item["severity"] = problem.severity == BuildSeverity::Error ? "error" : "warning";
        item["message"] = problem.message;
        problems.push_back(std::move(item));
    }
    entry["problems"] = std::move(problems);
    return entry;
}

// The flat entry for an id, read from the changed project.
Json entryFor(const Project& project, const Id& id) {
    const Floor* floor = findFloorContaining(project.plan, id);
    const Flat* flat = floor == nullptr ? nullptr : findFlat(*floor, id);
    return flat == nullptr ? Json::object() : flatEntry(project.plan, *floor, *flat);
}

// Adds a flat. The floor is --floor, or the floor of the first room or the front door given.
Answer flatAdd(const RunContext& context, const EditOptions& options) {
    const std::string command = "flat add";
    return editProject(command, context, options.project, [&](Document& document) {
        const Plan& plan = document.plan();
        std::string floorId = options.floor;
        if (floorId.empty()) {
            const Id& hint = !options.rooms.empty() ? options.rooms.front() : options.frontDoor;
            const Floor* found = hint.empty() ? nullptr : findFloorContaining(plan, hint);
            if (found == nullptr) {
                return badArguments(command, "bad_arguments", "Give --floor, or --room or --front-door of an existing object.");
            }
            floorId = found->id;
        }
        Flat flat;
        flat.name = options.name;
        flat.rooms = options.rooms;
        if (!options.frontDoor.empty()) {
            flat.frontDoor = options.frontDoor;
        }
        auto added = std::make_unique<AddFlatCommand>(floorId, flat);
        const AddFlatCommand* raw = added.get();
        Answer refused;
        if (!runCommand(command, document, std::move(added), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), raw->newFlatId()));
    });
}

// Changes a flat as one step. What is left out stays.
Answer flatSet(const RunContext& context, const EditOptions& options) {
    const std::string command = "flat set";
    const bool any = !options.name.empty() || !options.rooms.empty() || !options.addRooms.empty() ||
                     !options.removeRooms.empty() || !options.frontDoor.empty() || options.noFrontDoor;
    if (!any) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --name, --rooms, --add-room, --remove-room, --front-door and --no-front-door.");
    }
    if (!options.frontDoor.empty() && options.noFrontDoor) {
        return badArguments(command, "bad_arguments", "Give --front-door or --no-front-door, not both.");
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Floor* floor = findFloorContaining(document.plan(), options.id);
        const Flat* current = floor == nullptr ? nullptr : findFlat(*floor, options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no flat " + options.id + "."));
        }
        Flat values = *current;
        if (!options.name.empty()) {
            values.name = options.name;
        }
        if (!options.rooms.empty()) {
            values.rooms = options.rooms;
        }
        for (const std::string& room : options.removeRooms) {
            std::erase(values.rooms, room);
        }
        for (const std::string& room : options.addRooms) {
            if (std::find(values.rooms.begin(), values.rooms.end(), room) == values.rooms.end()) {
                values.rooms.push_back(room);
            }
        }
        if (options.noFrontDoor) {
            values.frontDoor.reset();
        } else if (!options.frontDoor.empty()) {
            values.frontDoor = options.frontDoor;
        }
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetFlatCommand>(options.id, values), refused)) {
            return refused;
        }
        return success(command, entryFor(document.project(), options.id));
    });
}

// Removes a flat. Its rooms and door stay.
Answer flatRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "flat remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveFlatCommand>(options.id); },
        [&](const Plan&, const RemoveFlatCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Lists the flats of every floor, or of one floor with --floor.
Answer flatList(const RunContext& context, const ListOptions& options) {
    const std::string command = "flat list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Plan& plan = document.plan();
    if (!options.floor.empty() && findFloor(plan, options.floor) == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no floor " + options.floor + "."));
    }
    Json flats = Json::array();
    for (const Floor& floor : plan.floors) {
        if (!options.floor.empty() && floor.id != options.floor) {
            continue;
        }
        for (const Flat& flat : floor.flats) {
            flats.push_back(flatEntry(plan, floor, flat));
        }
    }
    Json result = Json::object();
    result["flats"] = std::move(flats);
    return success(command, std::move(result));
}

}

std::vector<CommandSpec> flatCommands() {
    CommandSpec add;
    add.words = {"flat", "add"};
    add.description = "Add a flat: a named group of rooms on one floor behind one front door. Plans without flats are "
                      "unchanged. A flat gets its own export group.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--name", options->name, "Name of the flat, up to 64 characters.")->required();
        sub.add_option("--floor", options->floor, "Floor of the flat. Default: the floor of the first room or door given.")
            ->type_name("id");
        sub.add_option("--rooms", options->rooms, "Rooms of the flat, separated by commas. A room is in one flat only.")
            ->type_name("ids")
            ->delimiter(',');
        sub.add_option("--front-door", options->frontDoor,
                       "Id of the flat's front door, a door on a wall of one of its rooms that opens onto a corridor "
                       "(a room of type hall) reaching a stair.")
            ->type_name("id");
        return [options](const RunContext& context) { return flatAdd(context, *options); };
    };

    CommandSpec set;
    set.words = {"flat", "set"};
    set.description = "Rename a flat, change its rooms or set its front door.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EditOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the flat.")->type_name("id")->required();
        sub.add_option("--name", options->name, "New name.");
        sub.add_option("--rooms", options->rooms, "Replace the rooms of the flat, separated by commas.")->type_name("ids")->delimiter(',');
        sub.add_option("--add-room", options->addRooms, "Rooms to add, separated by commas.")->type_name("ids")->delimiter(',');
        sub.add_option("--remove-room", options->removeRooms, "Rooms to take out, separated by commas.")
            ->type_name("ids")
            ->delimiter(',');
        sub.add_option("--front-door", options->frontDoor, "Id of the front door.")->type_name("id");
        sub.add_flag("--no-front-door", options->noFrontDoor, "Take the front door off the flat.");
        return [options](const RunContext& context) { return flatSet(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"flat", "remove"};
    remove.description = "Remove a flat. Its rooms and door stay.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the flat.")->type_name("id")->required();
        return [options](const RunContext& context) { return flatRemove(context, *options); };
    };

    CommandSpec list;
    list.words = {"flat", "list"};
    list.description = "List the flats with their rooms, front door and the problems the plan check finds: a front door "
                       "that does not open onto a corridor, or a corridor that reaches no stair.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--floor", options->floor, "Only the flats of this floor.")->type_name("id");
        return [options](const RunContext& context) { return flatList(context, *options); };
    };

    return {add, set, remove, list};
}

}

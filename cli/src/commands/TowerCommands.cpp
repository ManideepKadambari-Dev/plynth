#include "../Common.h"

#include <plynth/core/RoundTowers.h>

#include <cmath>
#include <exception>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

struct AddOptions {
    std::string project;
    std::string centre; // x,y
    std::optional<double> radius;
    std::optional<double> thickness;
    std::optional<int> arcs;
    std::string fromFloor;
    std::string toFloor;
};

// Reads two numbers split by a comma. Empty for anything else.
std::optional<PlanXY> parsePosition(const std::string& text) {
    const std::size_t comma = text.find(',');
    if (comma == std::string::npos) {
        return std::nullopt;
    }
    const std::string first = text.substr(0, comma);
    const std::string second = text.substr(comma + 1);
    try {
        std::size_t usedX = 0;
        std::size_t usedY = 0;
        const double x = std::stod(first, &usedX);
        const double y = std::stod(second, &usedY);
        if (usedX != first.size() || usedY != second.size() || !std::isfinite(x) || !std::isfinite(y)) {
            return std::nullopt;
        }
        return PlanXY{x, y};
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

// What a tower added: its values and, for each floor, the room, walls and points it made.
Json towerEntry(const Document& document, const RoundTower& tower, const std::vector<RoundTowerFloorIds>& added) {
    Json entry = Json::object();
    Json centre = Json::object();
    centre["x"] = tower.centre.x;
    centre["y"] = tower.centre.y;
    entry["centre"] = std::move(centre);
    entry["radius"] = tower.radius;
    entry["thickness"] = tower.thickness;
    entry["arcs"] = tower.arcs;
    entry["from_floor"] = tower.fromFloor;
    entry["to_floor"] = tower.toFloor;
    Json floors = Json::array();
    for (const RoundTowerFloorIds& ids : added) {
        Json floorJson = Json::object();
        floorJson["floor"] = ids.floor;
        const Floor* floor = findFloor(document.plan(), ids.floor);
        const Room* room = floor ? findRoom(*floor, ids.room) : nullptr;
        floorJson["room"] = room ? roomEntry(*floor, *room) : Json(ids.room);
        Json walls = Json::array();
        for (const Id& id : ids.walls) {
            const Wall* wall = floor ? findWall(*floor, id) : nullptr;
            walls.push_back(wall ? wallEntry(*floor, *wall) : Json(id));
        }
        floorJson["walls"] = std::move(walls);
        Json points = Json::array();
        for (const Id& id : ids.points) points.push_back(id);
        floorJson["points"] = std::move(points);
        floors.push_back(std::move(floorJson));
    }
    entry["floors"] = std::move(floors);
    return entry;
}

// Adds a round tower. The floors default to the first and the last floor.
Answer towerAdd(const RunContext& context, const AddOptions& options) {
    const std::string command = "tower add";
    const std::optional<PlanXY> centre = parsePosition(options.centre);
    if (!centre) {
        return badArguments(command, "bad_arguments", "--centre is two numbers in metres: x,y.");
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Plan& plan = document.plan();
        RoundTower tower;
        tower.centre = *centre;
        tower.radius = *options.radius;
        if (options.thickness) {
            tower.thickness = *options.thickness;
        }
        if (options.arcs) {
            tower.arcs = *options.arcs;
        }
        tower.fromFloor = options.fromFloor.empty() ? plan.floors.front().id : options.fromFloor;
        tower.toFloor = options.toFloor.empty() ? plan.floors.back().id : options.toFloor;
        auto added = std::make_unique<AddRoundTowerCommand>(tower);
        const AddRoundTowerCommand* raw = added.get();
        Answer refused;
        if (!runCommand(command, document, std::move(added), refused)) {
            return refused;
        }
        return success(command, towerEntry(document, tower, raw->added()));
    });
}

}

std::vector<CommandSpec> towerCommands() {
    CommandSpec add;
    add.words = {"tower", "add"};
    add.description = "Add a round tower: on each floor of a range, points round a circle joined by curved walls, and "
                      "a room inside them, as one step. Openings, cladding and roofs then work on it as on any wall.";
    add.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<AddOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--centre", options->centre, "Centre of the tower on the plan: x,y in metres.")
            ->type_name("x,y")
            ->required();
        sub.add_option("--radius", options->radius, "Radius to the centre line of the wall, 0.5 to 50 metres.")
            ->type_name("metres")
            ->required();
        sub.add_option("--thickness", options->thickness, "Wall thickness in metres, less than the radius. Default: 0.2.")
            ->type_name("metres");
        sub.add_option("--arcs", options->arcs, "How many curved walls make the circle, 2 to 16. Default: 4.")
            ->type_name("n");
        sub.add_option("--from-floor", options->fromFloor, "The lowest floor of the tower. Default: the first floor.")
            ->type_name("id");
        sub.add_option("--to-floor", options->toFloor, "The highest floor of the tower. Default: the last floor.")
            ->type_name("id");
        return [options](const RunContext& context) { return towerAdd(context, *options); };
    };
    return {add};
}

}

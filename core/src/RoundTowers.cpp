#include "plynth/core/RoundTowers.h"

#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <utility>

namespace plynth {

namespace {

// Says whether a number is finite and between two limits.
bool within(double value, double low, double high)
{
    return std::isfinite(value) && value >= low && value <= high;
}

// The plan indices of the lowest and highest floor of a tower, empty when a floor is missing or they are the wrong
// way round.
std::optional<std::pair<std::size_t, std::size_t>> towerRange(const Plan& plan, const RoundTower& tower)
{
    const std::optional<std::size_t> from = floorIndex(plan, tower.fromFloor);
    const std::optional<std::size_t> to = floorIndex(plan, tower.toFloor);
    if (!from || !to || *from > *to) return std::nullopt;
    return std::make_pair(*from, *to);
}

}

// Checks a tower's numbers and floors against a plan.
Status checkRoundTower(const RoundTower& tower, const Plan& plan)
{
    if (!std::isfinite(tower.centre.x) || !std::isfinite(tower.centre.y)) {
        return fail(ErrorCode::InvalidValue, "The tower centre must be finite numbers.");
    }
    if (!within(tower.radius, kMinTowerRadius, kMaxTowerRadius)) {
        return fail(ErrorCode::InvalidValue, "The tower radius must be from 0.5 to 50 metres.");
    }
    if (!(std::isfinite(tower.thickness) && tower.thickness > 0.0)) {
        return fail(ErrorCode::InvalidValue, "The tower wall thickness must be a number above zero.");
    }
    if (!(tower.thickness < tower.radius)) {
        return fail(ErrorCode::InvalidValue, "The tower wall must be thinner than the tower radius.");
    }
    if (tower.arcs < kMinTowerArcs || tower.arcs > kMaxTowerArcs) {
        return fail(ErrorCode::InvalidValue, "A tower has from 2 to 16 curved walls.");
    }
    for (const Id* floorId : {&tower.fromFloor, &tower.toFloor}) {
        if (!findFloor(plan, *floorId)) return fail(ErrorCode::NotFound, "There is no floor " + *floorId + ".");
    }
    if (!towerRange(plan, tower)) {
        return fail(ErrorCode::InvalidValue, "The lowest floor of a tower must not be above its highest floor.");
    }
    return {};
}

// Places one point for each arc on the circle, starting straight above the centre.
std::vector<PlanXY> roundTowerPoints(const RoundTower& tower)
{
    std::vector<PlanXY> out;
    if (tower.arcs <= 0) return out;
    for (int k = 0; k < tower.arcs; ++k) {
        const double angle = -std::numbers::pi / 2.0 + 2.0 * std::numbers::pi * k / tower.arcs;
        out.push_back({tower.centre.x + tower.radius * std::cos(angle), tower.centre.y + tower.radius * std::sin(angle)});
    }
    return out;
}

// The points go round with the centre on each wall's right side, so every wall bends to its left, away from it.
double roundTowerBulge(const RoundTower& tower)
{
    if (tower.arcs <= 0) return 0.0;
    return -tower.radius * (1.0 - std::cos(std::numbers::pi / tower.arcs));
}

AddRoundTowerCommand::AddRoundTowerCommand(RoundTower tower) : tower_(std::move(tower)) {}

const std::vector<RoundTowerFloorIds>& AddRoundTowerCommand::added() const
{
    return ids_;
}

std::string AddRoundTowerCommand::name() const
{
    return "Add round tower";
}

// Adds the points, walls and room of the tower on every floor of its range, with the ids of the first apply.
Status AddRoundTowerCommand::apply(Project& project)
{
    if (const Status s = checkRoundTower(tower_, project.plan); !s.ok()) return s;
    const auto range = towerRange(project.plan, tower_);
    const std::size_t count = range->second - range->first + 1;
    const bool redo = !ids_.empty();
    if (redo) {
        if (ids_.size() != count) return fail(ErrorCode::InvalidValue, "The floors of the tower have changed.");
        for (const RoundTowerFloorIds& floorIds : ids_) {
            std::vector<Id> all = floorIds.points;
            all.insert(all.end(), floorIds.walls.begin(), floorIds.walls.end());
            all.push_back(floorIds.room);
            for (const Id& id : all) {
                if (idInUse(project.plan, id)) return fail(ErrorCode::AlreadyExists, "The id " + id + " is already used.");
            }
        }
    }

    Plan& plan = project.plan;
    previous_.assign(plan.floors.begin() + static_cast<std::ptrdiff_t>(range->first),
                     plan.floors.begin() + static_cast<std::ptrdiff_t>(range->second + 1));
    const std::vector<PlanXY> positions = roundTowerPoints(tower_);
    const double bulge = roundTowerBulge(tower_);
    std::vector<RoundTowerFloorIds> made;
    for (std::size_t i = range->first; i <= range->second; ++i) {
        Floor& floor = plan.floors[i];
        const RoundTowerFloorIds* kept = redo ? &ids_[i - range->first] : nullptr;
        RoundTowerFloorIds ids;
        ids.floor = floor.id;
        for (std::size_t k = 0; k < positions.size(); ++k) {
            Point point;
            point.id = kept ? kept->points[k] : newId(plan, kPointIdPrefix);
            point.x = positions[k].x;
            point.y = positions[k].y;
            ids.points.push_back(point.id);
            floor.points.push_back(std::move(point));
        }
        for (std::size_t k = 0; k < positions.size(); ++k) {
            Wall wall;
            wall.id = kept ? kept->walls[k] : newId(plan, kWallIdPrefix);
            wall.from = ids.points[k];
            wall.to = ids.points[(k + 1) % positions.size()];
            wall.thickness = tower_.thickness;
            wall.bulge = bulge;
            ids.walls.push_back(wall.id);
            floor.walls.push_back(std::move(wall));
        }
        Room room;
        room.id = kept ? kept->room : newId(plan, kRoomIdPrefix);
        room.walls = ids.walls;
        ids.room = room.id;
        floor.rooms.push_back(std::move(room));
        made.push_back(std::move(ids));
    }
    ids_ = std::move(made);
    return {};
}

// Puts the floors of the range back as they were.
void AddRoundTowerCommand::undo(Project& project)
{
    for (const Floor& old : previous_) {
        if (Floor* floor = findFloor(project.plan, old.id)) *floor = old;
    }
    previous_.clear();
}

unsigned AddRoundTowerCommand::changes() const
{
    return Change::Points | Change::Walls | Change::Rooms;
}

Id AddRoundTowerCommand::floorId() const
{
    return tower_.fromFloor;
}

}

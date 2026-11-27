#include "plynth/core/commands/FacadeCommands.h"

#include "plynth/core/Facade.h"

#include "CommandSupport.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace plynth {

namespace {

// Finds a cladding zone with its floor and wall. NotFound when no floor has it.
Status findZone(Project& project, const Id& zoneId, Floor*& floor, Wall*& wall, CladdingZone*& zone)
{
    for (Floor& f : project.plan.floors) {
        Wall* holder = nullptr;
        if (CladdingZone* found = findCladding(f, zoneId, &holder)) {
            floor = &f;
            wall = holder;
            zone = found;
            return {};
        }
    }
    return fail(ErrorCode::NotFound, "There is no cladding zone " + zoneId + ".");
}

// Finds an opening with its floor. NotFound when no floor has it.
Status findOpeningForEdit(Project& project, const Id& openingId, Floor*& floor, Opening*& opening)
{
    for (Floor& f : project.plan.floors) {
        if (Opening* found = findOpening(f, openingId)) {
            floor = &f;
            opening = found;
            return {};
        }
    }
    return fail(ErrorCode::NotFound, "There is no opening " + openingId + ".");
}

}

AddCladdingCommand::AddCladdingCommand(Id wallId, CladdingZone zone) : wallId_(std::move(wallId)), zone_(std::move(zone))
{
    zone_.id.clear();
}

// The id of the new zone, empty until the first apply.
const Id& AddCladdingCommand::newCladdingId() const
{
    return zone_.id;
}

std::string AddCladdingCommand::name() const
{
    return "Add cladding";
}

// Adds the zone to the wall after checking it, with a new id on the first call and the same id on redo.
Status AddCladdingCommand::apply(Project& project)
{
    Floor* floor = detail::floorOfWall(project.plan, wallId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no wall " + wallId_ + ".");
    Wall* wall = findWall(*floor, wallId_);
    CladdingZone candidate = zone_;
    if (candidate.id.empty()) {
        candidate.id = newId(project.plan, kCladdingIdPrefix);
    } else if (idInUse(project.plan, candidate.id)) {
        return fail(ErrorCode::AlreadyExists, "The id " + candidate.id + " is already used.");
    }
    if (Status s = checkCladding(candidate, *floor, *wall); !s.ok()) return s;
    zone_.id = candidate.id;
    floorId_ = floor->id;
    wall->cladding.push_back(std::move(candidate));
    return {};
}

// Takes the zone that apply added off its wall.
void AddCladdingCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    Wall* wall = floor ? findWall(*floor, wallId_) : nullptr;
    if (!wall) return;
    std::erase_if(wall->cladding, [&](const CladdingZone& z) { return z.id == zone_.id; });
}

unsigned AddCladdingCommand::changes() const
{
    return Change::Walls;
}

Id AddCladdingCommand::floorId() const
{
    return floorId_;
}

SetCladdingCommand::SetCladdingCommand(Id zoneId, CladdingZone values, int mergeKey)
    : zoneId_(std::move(zoneId)), values_(std::move(values)), mergeKey_(mergeKey)
{
}

std::string SetCladdingCommand::name() const
{
    return "Change cladding";
}

// Gives the zone its new values after checking them on its wall.
Status SetCladdingCommand::apply(Project& project)
{
    Floor* floor = nullptr;
    Wall* wall = nullptr;
    CladdingZone* zone = nullptr;
    if (Status s = findZone(project, zoneId_, floor, wall, zone); !s.ok()) return s;
    CladdingZone candidate = values_;
    candidate.id = zone->id;
    if (Status s = checkCladding(candidate, *floor, *wall); !s.ok()) return s;
    floorId_ = floor->id;
    previous_ = *zone;
    *zone = std::move(candidate);
    return {};
}

// Puts the zone's old values back.
void SetCladdingCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    if (CladdingZone* zone = findCladding(*floor, zoneId_)) *zone = previous_;
}

unsigned SetCladdingCommand::changes() const
{
    return Change::Walls;
}

Id SetCladdingCommand::floorId() const
{
    return floorId_;
}

// Takes over the later values of the same zone in the same series of changes.
bool SetCladdingCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetCladdingCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->zoneId_ != zoneId_) return false;
    values_ = other->values_;
    return true;
}

RemoveCladdingCommand::RemoveCladdingCommand(Id zoneId) : zoneId_(std::move(zoneId)) {}

std::string RemoveCladdingCommand::name() const
{
    return "Remove cladding";
}

// Takes the zone off its wall, remembering where it was in the wall's list.
Status RemoveCladdingCommand::apply(Project& project)
{
    Floor* floor = nullptr;
    Wall* wall = nullptr;
    CladdingZone* zone = nullptr;
    if (Status s = findZone(project, zoneId_, floor, wall, zone); !s.ok()) return s;
    floorId_ = floor->id;
    wallId_ = wall->id;
    removed_ = *zone;
    index_ = static_cast<std::size_t>(zone - wall->cladding.data());
    wall->cladding.erase(wall->cladding.begin() + static_cast<std::ptrdiff_t>(index_));
    return {};
}

// Puts the zone back at the same place in its wall's list.
void RemoveCladdingCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    Wall* wall = floor ? findWall(*floor, wallId_) : nullptr;
    if (!wall) return;
    const std::size_t at = std::min(index_, wall->cladding.size());
    wall->cladding.insert(wall->cladding.begin() + static_cast<std::ptrdiff_t>(at), removed_);
}

unsigned RemoveCladdingCommand::changes() const
{
    return Change::Walls;
}

Id RemoveCladdingCommand::floorId() const
{
    return floorId_;
}

SetOpeningFillCommand::SetOpeningFillCommand(Id openingId, std::optional<std::string> fill)
    : openingId_(std::move(openingId)), fill_(std::move(fill))
{
}

std::string SetOpeningFillCommand::name() const
{
    return "Set opening fill";
}

// Sets the fill after checking it is registered and fits the opening's type.
Status SetOpeningFillCommand::apply(Project& project)
{
    Floor* floor = nullptr;
    Opening* opening = nullptr;
    if (Status s = findOpeningForEdit(project, openingId_, floor, opening); !s.ok()) return s;
    if (Status s = checkOpeningFill(fill_, opening->type); !s.ok()) return s;
    floorId_ = floor->id;
    previous_ = opening->fill;
    opening->fill = fill_;
    return {};
}

// Puts the old fill back.
void SetOpeningFillCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    if (Opening* opening = findOpening(*floor, openingId_)) opening->fill = previous_;
}

unsigned SetOpeningFillCommand::changes() const
{
    return Change::Openings;
}

Id SetOpeningFillCommand::floorId() const
{
    return floorId_;
}

}

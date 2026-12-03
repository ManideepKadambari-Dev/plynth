#include "plynth/core/commands/PergolaCommands.h"

#include "plynth/core/Pergolas.h"

#include <algorithm>
#include <utility>

namespace plynth {

AddPergolaCommand::AddPergolaCommand(Id floorId, Pergola pergola) : floorId_(std::move(floorId)), pergola_(std::move(pergola))
{
    pergola_.id.clear();
}

// The id of the new pergola, empty until the first apply.
const Id& AddPergolaCommand::newPergolaId() const
{
    return pergola_.id;
}

std::string AddPergolaCommand::name() const
{
    return "Add pergola";
}

// Checks the pergola and adds it at the end of the floor's list, with the same id on redo.
Status AddPergolaCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (const Status s = checkPergola(pergola_, *floor); !s.ok()) return s;
    Pergola pergola = pergola_;
    if (pergola.id.empty()) pergola.id = newId(project.plan, kPergolaIdPrefix);
    pergola_.id = pergola.id;
    floor->pergolas.push_back(std::move(pergola));
    return {};
}

// Removes the pergola that apply added.
void AddPergolaCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    std::erase_if(floor->pergolas, [&](const Pergola& p) { return p.id == pergola_.id; });
}

unsigned AddPergolaCommand::changes() const
{
    return Change::Outdoor;
}

Id AddPergolaCommand::floorId() const
{
    return floorId_;
}

SetPergolaCommand::SetPergolaCommand(Id pergolaId, Pergola values, int mergeKey)
    : pergolaId_(std::move(pergolaId)), values_(std::move(values)), mergeKey_(mergeKey)
{
    values_.id = pergolaId_;
}

std::string SetPergolaCommand::name() const
{
    return "Change pergola";
}

// Checks the new values and puts them on the pergola, keeping its id.
Status SetPergolaCommand::apply(Project& project)
{
    for (Floor& floor : project.plan.floors) {
        Pergola* pergola = findPergola(floor, pergolaId_);
        if (!pergola) continue;
        if (const Status s = checkPergola(values_, floor); !s.ok()) return s;
        floorId_ = floor.id;
        previous_ = *pergola;
        *pergola = values_;
        return {};
    }
    return fail(ErrorCode::NotFound, "There is no pergola " + pergolaId_ + ".");
}

// Puts the pergola back as it was.
void SetPergolaCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    if (Pergola* pergola = findPergola(*floor, pergolaId_)) *pergola = previous_;
}

unsigned SetPergolaCommand::changes() const
{
    return Change::Outdoor;
}

Id SetPergolaCommand::floorId() const
{
    return floorId_;
}

// Takes over a later change of the same pergola in the same drag.
bool SetPergolaCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetPergolaCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->pergolaId_ != pergolaId_) return false;
    values_ = other->values_;
    return true;
}

}

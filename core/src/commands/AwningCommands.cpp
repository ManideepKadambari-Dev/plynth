#include "plynth/core/commands/AwningCommands.h"

#include "plynth/core/Awnings.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace plynth {

namespace {

// An awning and the floor it is on.
struct Located {
    Floor* floor = nullptr;
    Awning* awning = nullptr;
};

// Finds an awning anywhere in the plan.
Located locate(Project& project, const Id& awningId)
{
    for (Floor& floor : project.plan.floors) {
        if (Awning* awning = findAwning(floor, awningId)) return {&floor, awning};
    }
    return {};
}

// The refusal for an awning that is not there.
Status noAwning(const Id& awningId)
{
    return fail(ErrorCode::NotFound, "There is no awning " + awningId + ".");
}

// Checks the values and that the style is registered.
Status checkValues(const Awning& awning)
{
    if (const Status s = checkAwning(awning); !s.ok()) return s;
    if (!findAwningStyle(awning.style)) {
        return fail(ErrorCode::InvalidValue, "There is no awning style " + awning.style + ".");
    }
    return {};
}

}

AddAwningCommand::AddAwningCommand(Id floorId, Awning awning) : floorId_(std::move(floorId)), awning_(std::move(awning))
{
    awning_.id.clear();
}

// The id of the new awning, empty until the first apply.
const Id& AddAwningCommand::newAwningId() const
{
    return awning_.id;
}

std::string AddAwningCommand::name() const
{
    return "Add awning";
}

// Checks the awning and adds it at the end of the floor's list, with the same id on redo.
Status AddAwningCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (const Status s = checkValues(awning_); !s.ok()) return s;
    if (!findWall(*floor, awning_.wall)) return fail(ErrorCode::NotFound, "There is no wall " + awning_.wall + " on this floor.");
    Awning awning = awning_;
    if (awning.id.empty()) awning.id = newId(project.plan, kAwningIdPrefix);
    awning_.id = awning.id;
    floor->awnings.push_back(std::move(awning));
    return {};
}

// Removes the awning that apply added.
void AddAwningCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    std::erase_if(floor->awnings, [&](const Awning& c) { return c.id == awning_.id; });
}

unsigned AddAwningCommand::changes() const
{
    return Change::Outdoor;
}

Id AddAwningCommand::floorId() const
{
    return floorId_;
}

SetAwningCommand::SetAwningCommand(Id awningId, Awning values, int mergeKey)
    : awningId_(std::move(awningId)), values_(std::move(values)), mergeKey_(mergeKey)
{
    values_.id = awningId_;
}

std::string SetAwningCommand::name() const
{
    return "Change awning";
}

// Checks the new values and puts them on the awning, keeping its id.
Status SetAwningCommand::apply(Project& project)
{
    const Located found = locate(project, awningId_);
    if (!found.awning) return noAwning(awningId_);
    if (const Status s = checkValues(values_); !s.ok()) return s;
    if (!findWall(*found.floor, values_.wall)) return fail(ErrorCode::NotFound, "There is no wall " + values_.wall + " on this floor.");
    floorId_ = found.floor->id;
    previous_ = *found.awning;
    *found.awning = values_;
    found.awning->id = awningId_;
    return {};
}

// Puts the awning back as it was.
void SetAwningCommand::undo(Project& project)
{
    const Located found = locate(project, awningId_);
    if (found.awning) *found.awning = previous_;
}

unsigned SetAwningCommand::changes() const
{
    return Change::Outdoor;
}

Id SetAwningCommand::floorId() const
{
    return floorId_;
}

// Takes over a later change of the same awning in the same drag.
bool SetAwningCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetAwningCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->awningId_ != awningId_) return false;
    values_ = other->values_;
    return true;
}

}

#include "plynth/core/commands/BayWindowCommands.h"

#include "plynth/core/BayWindows.h"

#include <algorithm>
#include <utility>

namespace plynth {

namespace {

// A bay window and the floor it is on.
struct Located {
    Floor* floor = nullptr;
    BayWindow* bay = nullptr;
};

// Finds a bay window anywhere in the plan.
Located locate(Project& project, const Id& bayId)
{
    for (Floor& floor : project.plan.floors) {
        if (BayWindow* bay = findBayWindow(floor, bayId)) return {&floor, bay};
    }
    return {};
}

}

AddBayWindowCommand::AddBayWindowCommand(Id floorId, BayWindow bay) : floorId_(std::move(floorId)), bay_(std::move(bay))
{
    bay_.id.clear();
}

// The id of the new bay window, empty until the first apply.
const Id& AddBayWindowCommand::newBayWindowId() const
{
    return bay_.id;
}

std::string AddBayWindowCommand::name() const
{
    return "Add bay window";
}

// Checks the bay window and adds it at the end of the floor's list, with the same id on redo.
Status AddBayWindowCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (const Status s = checkBayWindow(bay_, project.plan, *floor); !s.ok()) return s;
    BayWindow bay = bay_;
    if (bay.id.empty()) bay.id = newId(project.plan, kBayWindowIdPrefix);
    bay_.id = bay.id;
    floor->bayWindows.push_back(std::move(bay));
    return {};
}

// Removes the bay window that apply added.
void AddBayWindowCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    std::erase_if(floor->bayWindows, [&](const BayWindow& b) { return b.id == bay_.id; });
}

unsigned AddBayWindowCommand::changes() const
{
    return Change::Outdoor;
}

Id AddBayWindowCommand::floorId() const
{
    return floorId_;
}

SetBayWindowCommand::SetBayWindowCommand(Id bayId, BayWindow values, int mergeKey)
    : bayId_(std::move(bayId)), values_(std::move(values)), mergeKey_(mergeKey)
{
    values_.id = bayId_;
}

std::string SetBayWindowCommand::name() const
{
    return "Change bay window";
}

// Checks the new values and puts them on the bay window, keeping its id.
Status SetBayWindowCommand::apply(Project& project)
{
    const Located found = locate(project, bayId_);
    if (!found.bay) return fail(ErrorCode::NotFound, "There is no bay window " + bayId_ + ".");
    if (const Status s = checkBayWindow(values_, project.plan, *found.floor); !s.ok()) return s;
    floorId_ = found.floor->id;
    previous_ = *found.bay;
    *found.bay = values_;
    found.bay->id = bayId_;
    return {};
}

// Puts the bay window back as it was.
void SetBayWindowCommand::undo(Project& project)
{
    const Located found = locate(project, bayId_);
    if (found.bay) *found.bay = previous_;
}

unsigned SetBayWindowCommand::changes() const
{
    return Change::Outdoor;
}

Id SetBayWindowCommand::floorId() const
{
    return floorId_;
}

// Takes over a later change of the same bay window in the same drag.
bool SetBayWindowCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetBayWindowCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->bayId_ != bayId_) return false;
    values_ = other->values_;
    return true;
}

}

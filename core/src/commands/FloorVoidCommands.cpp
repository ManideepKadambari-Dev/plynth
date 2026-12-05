#include "plynth/core/commands/FloorVoidCommands.h"

#include "plynth/core/FloorVoids.h"

#include <utility>
#include <vector>

namespace plynth {

namespace {

// A void and the floor it is on.
struct Located {
    Floor* floor = nullptr;
    FloorVoid* floorVoid = nullptr;
};

// Finds a void anywhere in the plan.
Located locate(Project& project, const Id& voidId)
{
    for (Floor& floor : project.plan.floors) {
        if (FloorVoid* found = findFloorVoid(floor, voidId)) return {&floor, found};
    }
    return {};
}

}

AddFloorVoidCommand::AddFloorVoidCommand(Id floorId, FloorVoid floorVoid)
    : floorId_(std::move(floorId)), void_(std::move(floorVoid))
{
    void_.id.clear();
}

// The id of the new void, empty until the first apply.
const Id& AddFloorVoidCommand::newFloorVoidId() const
{
    return void_.id;
}

std::string AddFloorVoidCommand::name() const
{
    return "Add floor void";
}

// Checks the void and adds it at the end of the floor's list, with the same id on redo.
Status AddFloorVoidCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (const Status s = checkFloorVoid(void_, project.plan, *floor); !s.ok()) return s;
    FloorVoid added = void_;
    if (added.id.empty()) added.id = newId(project.plan, kFloorVoidIdPrefix);
    void_.id = added.id;
    floor->voids.push_back(std::move(added));
    return {};
}

// Removes the void that apply added.
void AddFloorVoidCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    std::erase_if(floor->voids, [&](const FloorVoid& v) { return v.id == void_.id; });
}

unsigned AddFloorVoidCommand::changes() const
{
    return Change::Rooms;
}

Id AddFloorVoidCommand::floorId() const
{
    return floorId_;
}

SetFloorVoidCommand::SetFloorVoidCommand(Id voidId, FloorVoid values, int mergeKey)
    : voidId_(std::move(voidId)), values_(std::move(values)), mergeKey_(mergeKey)
{
    values_.id = voidId_;
}

std::string SetFloorVoidCommand::name() const
{
    return "Change floor void";
}

// Checks the new values and puts them on the void, keeping its id.
Status SetFloorVoidCommand::apply(Project& project)
{
    const Located found = locate(project, voidId_);
    if (!found.floorVoid) return fail(ErrorCode::NotFound, "There is no floor void " + voidId_ + ".");
    if (const Status s = checkFloorVoid(values_, project.plan, *found.floor); !s.ok()) return s;
    floorId_ = found.floor->id;
    previous_ = *found.floorVoid;
    *found.floorVoid = values_;
    found.floorVoid->id = voidId_;
    return {};
}

// Puts the void back as it was.
void SetFloorVoidCommand::undo(Project& project)
{
    const Located found = locate(project, voidId_);
    if (found.floorVoid) *found.floorVoid = previous_;
}

unsigned SetFloorVoidCommand::changes() const
{
    return Change::Rooms;
}

Id SetFloorVoidCommand::floorId() const
{
    return floorId_;
}

// Takes over a later change of the same void in the same drag.
bool SetFloorVoidCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetFloorVoidCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->voidId_ != voidId_) return false;
    values_ = other->values_;
    return true;
}

}

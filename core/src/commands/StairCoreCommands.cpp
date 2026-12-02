#include "plynth/core/commands/StairCoreCommands.h"

#include "plynth/core/Geometry.h"
#include "plynth/core/StairCores.h"

#include "parts/DeckShape.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace plynth {

namespace {

// Checks the values of a core against the plan: its floors exist in the right order and its outline is simple.
Status checkAgainstPlan(const Plan& plan, const StairCore& core)
{
    if (const Status s = checkStairCore(core); !s.ok()) return s;
    for (const Id* floorId : {&core.fromFloor, &core.toFloor}) {
        if (!findFloor(plan, *floorId)) return fail(ErrorCode::NotFound, "There is no floor " + *floorId + ".");
    }
    if (!stairCoreRange(plan, core)) {
        return fail(ErrorCode::InvalidValue, "The lowest floor of a stair core must not be above its highest floor.");
    }
    std::vector<Vec2> points;
    for (const PlanXY& p : core.outline) points.push_back({p.x, p.y});
    if (!deckshape::simpleOutline(points)) {
        return fail(ErrorCode::InvalidValue, "The stair core outline must not cross itself.");
    }
    return {};
}

// The refusal for a core that is not there.
Status noStairCore(const Id& coreId)
{
    return fail(ErrorCode::NotFound, "There is no stair core " + coreId + ".");
}

unsigned coreChanges()
{
    return Change::Outdoor | Change::Walls | Change::Rooms;
}

}

AddStairCoreCommand::AddStairCoreCommand(StairCore core) : core_(std::move(core))
{
    core_.id.clear();
}

// The id of the new core, empty until the first apply.
const Id& AddStairCoreCommand::newStairCoreId() const
{
    return core_.id;
}

std::string AddStairCoreCommand::name() const
{
    return "Add stair core";
}

// Checks the core and adds it at the end of the plan's list, with the same id on redo.
Status AddStairCoreCommand::apply(Project& project)
{
    if (const Status s = checkAgainstPlan(project.plan, core_); !s.ok()) return s;
    StairCore core = core_;
    if (core.id.empty()) core.id = newId(project.plan, kStairCoreIdPrefix);
    core_.id = core.id;
    project.plan.stairCores.push_back(std::move(core));
    return {};
}

// Removes the core that apply added.
void AddStairCoreCommand::undo(Project& project)
{
    std::erase_if(project.plan.stairCores, [&](const StairCore& c) { return c.id == core_.id; });
}

unsigned AddStairCoreCommand::changes() const
{
    return coreChanges();
}

SetStairCoreCommand::SetStairCoreCommand(Id coreId, StairCore values, int mergeKey)
    : coreId_(std::move(coreId)), values_(std::move(values)), mergeKey_(mergeKey)
{
    values_.id = coreId_;
}

std::string SetStairCoreCommand::name() const
{
    return "Change stair core";
}

// Checks the new values and puts them on the core, keeping its id.
Status SetStairCoreCommand::apply(Project& project)
{
    StairCore* found = findStairCore(project.plan, coreId_);
    if (!found) return noStairCore(coreId_);
    if (const Status s = checkAgainstPlan(project.plan, values_); !s.ok()) return s;
    previous_ = *found;
    *found = values_;
    return {};
}

// Puts the core back as it was.
void SetStairCoreCommand::undo(Project& project)
{
    if (StairCore* found = findStairCore(project.plan, coreId_)) *found = previous_;
}

unsigned SetStairCoreCommand::changes() const
{
    return coreChanges();
}

// Takes over a later change of the same core in the same drag.
bool SetStairCoreCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetStairCoreCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->coreId_ != coreId_) return false;
    values_ = other->values_;
    return true;
}

RemoveStairCoreCommand::RemoveStairCoreCommand(Id coreId) : coreId_(std::move(coreId)) {}

std::string RemoveStairCoreCommand::name() const
{
    return "Remove stair core";
}

// Removes the core, remembering its place in the list.
Status RemoveStairCoreCommand::apply(Project& project)
{
    StairCore* found = findStairCore(project.plan, coreId_);
    if (!found) return noStairCore(coreId_);
    index_ = static_cast<std::size_t>(found - project.plan.stairCores.data());
    removed_ = *found;
    project.plan.stairCores.erase(project.plan.stairCores.begin() + static_cast<std::ptrdiff_t>(index_));
    return {};
}

// Puts the core back at its old place.
void RemoveStairCoreCommand::undo(Project& project)
{
    const std::size_t at = std::min(index_, project.plan.stairCores.size());
    project.plan.stairCores.insert(project.plan.stairCores.begin() + static_cast<std::ptrdiff_t>(at), removed_);
}

unsigned RemoveStairCoreCommand::changes() const
{
    return coreChanges();
}

}

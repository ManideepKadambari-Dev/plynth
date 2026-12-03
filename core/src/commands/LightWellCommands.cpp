#include "plynth/core/commands/LightWellCommands.h"

#include "plynth/core/BelowGround.h"

#include <algorithm>
#include <utility>

namespace plynth {

namespace {

// A light well and the floor it is on.
struct Located {
    Floor* floor = nullptr;
    LightWell* well = nullptr;
};

// Finds a light well anywhere in the plan.
Located locate(Project& project, const Id& wellId)
{
    for (Floor& floor : project.plan.floors) {
        if (LightWell* well = findLightWell(floor, wellId)) return {&floor, well};
    }
    return {};
}

}

AddLightWellCommand::AddLightWellCommand(Id floorId, LightWell well) : floorId_(std::move(floorId)), well_(std::move(well))
{
    well_.id.clear();
}

// The id of the new light well, empty until the first apply.
const Id& AddLightWellCommand::newLightWellId() const
{
    return well_.id;
}

std::string AddLightWellCommand::name() const
{
    return "Add light well";
}

// Checks the light well and adds it at the end of the floor's list, with the same id on redo.
Status AddLightWellCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (const Status s = checkLightWell(well_, project.plan, *floor); !s.ok()) return s;
    LightWell well = well_;
    if (well.id.empty()) well.id = newId(project.plan, kLightWellIdPrefix);
    well_.id = well.id;
    floor->lightWells.push_back(std::move(well));
    return {};
}

// Removes the light well that apply added.
void AddLightWellCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    std::erase_if(floor->lightWells, [&](const LightWell& w) { return w.id == well_.id; });
}

unsigned AddLightWellCommand::changes() const
{
    return Change::Outdoor;
}

Id AddLightWellCommand::floorId() const
{
    return floorId_;
}

SetLightWellCommand::SetLightWellCommand(Id wellId, LightWell values, int mergeKey)
    : wellId_(std::move(wellId)), values_(std::move(values)), mergeKey_(mergeKey)
{
    values_.id = wellId_;
}

std::string SetLightWellCommand::name() const
{
    return "Change light well";
}

// Checks the new values and puts them on the light well, keeping its id.
Status SetLightWellCommand::apply(Project& project)
{
    const Located found = locate(project, wellId_);
    if (!found.well) return fail(ErrorCode::NotFound, "There is no light well " + wellId_ + ".");
    if (const Status s = checkLightWell(values_, project.plan, *found.floor); !s.ok()) return s;
    floorId_ = found.floor->id;
    previous_ = *found.well;
    *found.well = values_;
    found.well->id = wellId_;
    return {};
}

// Puts the light well back as it was.
void SetLightWellCommand::undo(Project& project)
{
    const Located found = locate(project, wellId_);
    if (found.well) *found.well = previous_;
}

unsigned SetLightWellCommand::changes() const
{
    return Change::Outdoor;
}

Id SetLightWellCommand::floorId() const
{
    return floorId_;
}

// Takes over a later change of the same light well in the same drag.
bool SetLightWellCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetLightWellCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->wellId_ != wellId_) return false;
    values_ = other->values_;
    return true;
}

}

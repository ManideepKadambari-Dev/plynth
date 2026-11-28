#include "plynth/core/commands/GroundCommands.h"

#include <utility>

namespace plynth {

SetGroundFloorCommand::SetGroundFloorCommand(std::optional<Id> floorId) : groundFloor_(std::move(floorId)) {}

std::string SetGroundFloorCommand::name() const
{
    return "Set ground floor";
}

// Marks the floor at ground level, remembering the one before.
Status SetGroundFloorCommand::apply(Project& project)
{
    if (groundFloor_ && !findFloor(project.plan, *groundFloor_)) {
        return fail(ErrorCode::NotFound, "There is no floor " + *groundFloor_ + ".");
    }
    previous_ = project.plan.groundFloor;
    project.plan.groundFloor = groundFloor_;
    return {};
}

// Puts the old ground floor back.
void SetGroundFloorCommand::undo(Project& project)
{
    project.plan.groundFloor = previous_;
}

unsigned SetGroundFloorCommand::changes() const
{
    return Change::Floors;
}

}

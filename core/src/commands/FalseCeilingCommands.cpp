#include "plynth/core/commands/FalseCeilingCommands.h"

#include "plynth/core/FalseCeilings.h"

#include "ceilings/CeilingShapes.h"

#include "StackSupport.h"

#include <utility>

namespace plynth {

// Checks the values, the style and the room left under the false ceiling.
Status checkFalseCeiling(const Floor& floor, const FalseCeiling& ceiling)
{
    if (const Status s = checkFalseCeilingValues(ceiling, std::string()); !s.ok()) return s;
    if (!findFalseCeilingStyle(ceiling.style)) {
        std::string names;
        for (const FalseCeilingStyle* style : allFalseCeilingStyles()) names += (names.empty() ? "" : ", ") + std::string(style->id());
        return fail(ErrorCode::InvalidValue, "There is no false ceiling style " + ceiling.style + ". The styles are " + names + ".");
    }
    if (floor.ceilingHeight - ceiling.drop < ceilings::kMinUnderside - 1e-9) {
        return fail(ErrorCode::InvalidValue, "The false ceiling would hang less than 1.8 metres above the floor. Use a smaller drop.");
    }
    return {};
}

SetFalseCeilingCommand::SetFalseCeilingCommand(Id roomId, std::optional<FalseCeiling> ceiling, int mergeKey)
    : roomId_(std::move(roomId)), ceiling_(std::move(ceiling)), mergeKey_(mergeKey)
{
}

std::string SetFalseCeilingCommand::name() const
{
    return ceiling_ ? "Change false ceiling" : "Remove false ceiling";
}

// Checks the new false ceiling and puts it on the room.
Status SetFalseCeilingCommand::apply(Project& project)
{
    Floor* floor = findFloorContaining(project.plan, roomId_);
    Room* room = floor ? findRoom(*floor, roomId_) : nullptr;
    if (!room) return fail(ErrorCode::NotFound, "There is no room " + roomId_ + ".");
    if (ceiling_) {
        if (const Status s = checkFalseCeiling(*floor, *ceiling_); !s.ok()) return s;
    }
    floorId_ = floor->id;
    previous_ = room->falseCeiling;
    room->falseCeiling = ceiling_;
    ceilingItems_.clear();
    followCeilings(*floor, ceilingItems_);
    return {};
}

// Puts the room's false ceiling back as it was, and the ceiling items where they were.
void SetFalseCeilingCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    if (Room* room = findRoom(*floor, roomId_)) room->falseCeiling = previous_;
    detail::restoreItems(*floor, ceilingItems_);
}

unsigned SetFalseCeilingCommand::changes() const
{
    return Change::Rooms | Change::Items;
}

Id SetFalseCeilingCommand::floorId() const
{
    return floorId_;
}

// Takes over a later change of the same room's false ceiling in the same drag.
bool SetFalseCeilingCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetFalseCeilingCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->roomId_ != roomId_) return false;
    ceiling_ = other->ceiling_;
    detail::mergeSaved(ceilingItems_, other->ceilingItems_);
    return true;
}

}

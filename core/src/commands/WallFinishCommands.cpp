#include "plynth/core/commands/WallFinishCommands.h"

#include "CommandSupport.h"
#include "plynth/core/HalfTimber.h"

#include <utility>

namespace plynth {

SetWallHalfTimberCommand::SetWallHalfTimberCommand(Id wallId, std::optional<HalfTimber> timber)
    : wallId_(std::move(wallId)), timber_(std::move(timber))
{
}

std::string SetWallHalfTimberCommand::name() const
{
    return timber_ ? "Set half-timber" : "Remove half-timber";
}

// Sets or clears the framing unless its values are refused.
Status SetWallHalfTimberCommand::apply(Project& project)
{
    Floor* floor = detail::floorOfWall(project.plan, wallId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no wall " + wallId_ + ".");
    if (timber_) {
        if (const Status s = checkHalfTimberValues(*timber_, std::string()); !s.ok()) return s;
        if (!findHalfTimberPattern(timber_->pattern)) {
            return fail(ErrorCode::NotFound, "There is no half-timber pattern \"" + timber_->pattern + "\".");
        }
        if (timber_->asset) {
            if (const Status s = checkPartAssetValues(*timber_->asset, std::string()); !s.ok()) return s;
        }
    }
    Wall* wall = findWall(*floor, wallId_);
    floorId_ = floor->id;
    previous_ = wall->halfTimber;
    wall->halfTimber = timber_;
    return {};
}

// Puts the old framing back.
void SetWallHalfTimberCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return;
    if (Wall* wall = findWall(*floor, wallId_)) wall->halfTimber = previous_;
}

unsigned SetWallHalfTimberCommand::changes() const
{
    return Change::Walls;
}

Id SetWallHalfTimberCommand::floorId() const
{
    return floorId_;
}

}

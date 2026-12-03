#include "plynth/core/commands/RuinCommands.h"

#include <utility>

namespace plynth {

SetRuinCommand::SetRuinCommand(std::optional<Ruin> ruin, int mergeKey) : ruin_(std::move(ruin)), mergeKey_(mergeKey) {}

std::string SetRuinCommand::name() const
{
    return ruin_ ? "Change ruin" : "Remove ruin";
}

// Checks the ruin and sets it, keeping the old one for undo.
Status SetRuinCommand::apply(Project& project)
{
    if (ruin_) {
        if (Status s = checkRuin(*ruin_, ""); !s.ok()) return s;
        if (ruin_->rubbleAsset) {
            if (Status s = checkPartAssetValues(*ruin_->rubbleAsset, ""); !s.ok()) return s;
        }
    }
    previous_ = project.plan.ruin;
    project.plan.ruin = ruin_;
    return {};
}

// Puts the ruin back as it was.
void SetRuinCommand::undo(Project& project)
{
    project.plan.ruin = previous_;
}

unsigned SetRuinCommand::changes() const
{
    return Change::Roofs;
}

// Takes the next change of the same drag into this one, keeping this one's old ruin for undo.
bool SetRuinCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetRuinCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_) return false;
    ruin_ = other->ruin_;
    return true;
}

}

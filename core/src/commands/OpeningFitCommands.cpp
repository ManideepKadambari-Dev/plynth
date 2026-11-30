#include "plynth/core/commands/OpeningFitCommands.h"

#include "plynth/core/OpeningAssets.h"

#include <utility>

namespace plynth {

SetOpeningFittingCommand::SetOpeningFittingCommand(Id openingId, OpeningFitting fitting, int mergeKey)
    : openingId_(std::move(openingId)), fitting_(std::move(fitting)), mergeKey_(mergeKey)
{
}

std::string SetOpeningFittingCommand::name() const
{
    return "Set opening fitting";
}

// Gives the opening its fit, trim and depth after checking them.
Status SetOpeningFittingCommand::apply(Project& project)
{
    for (Floor& floor : project.plan.floors) {
        Opening* opening = findOpening(floor, openingId_);
        if (!opening) continue;
        if (Status s = checkOpeningFitting(floor, *opening, fitting_.fit, fitting_.trim, fitting_.depth); !s.ok()) return s;
        floorId_ = floor.id;
        previous_ = {opening->fit, opening->trim, opening->depth};
        opening->fit = fitting_.fit;
        opening->trim = fitting_.trim;
        opening->depth = fitting_.depth;
        return {};
    }
    return fail(ErrorCode::NotFound, "There is no opening " + openingId_ + ".");
}

// Puts the old fitting back.
void SetOpeningFittingCommand::undo(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    Opening* opening = floor ? findOpening(*floor, openingId_) : nullptr;
    if (!opening) return;
    opening->fit = previous_.fit;
    opening->trim = previous_.trim;
    opening->depth = previous_.depth;
}

unsigned SetOpeningFittingCommand::changes() const
{
    return Change::Openings;
}

Id SetOpeningFittingCommand::floorId() const
{
    return floorId_;
}

// Takes over the later fitting of the same opening in the same drag.
bool SetOpeningFittingCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetOpeningFittingCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_ || other->openingId_ != openingId_) return false;
    fitting_ = other->fitting_;
    return true;
}

}

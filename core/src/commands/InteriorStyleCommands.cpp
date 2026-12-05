#include "plynth/core/commands/InteriorStyleCommands.h"

#include <utility>

namespace plynth {

ApplyInteriorStyleCommand::ApplyInteriorStyleCommand(std::optional<Id> room, std::string styleId)
    : room_(std::move(room)), styleId_(std::move(styleId))
{
}

std::string ApplyInteriorStyleCommand::name() const
{
    return "Apply interior style";
}

// Refuses every style until interior styles can be read.
Status ApplyInteriorStyleCommand::apply(Project& project)
{
    (void)project;
    return fail(ErrorCode::NotFound, "There is no interior style " + styleId_ + ".");
}

// Puts the project back as it was before the style.
void ApplyInteriorStyleCommand::undo(Project& project)
{
    project = before_;
}

unsigned ApplyInteriorStyleCommand::changes() const
{
    return Change::Rooms | Change::Lights | Change::Settings;
}

}

#include "plynth/core/commands/LookSettingsCommands.h"

#include <utility>

namespace plynth {

SetLookSettingsCommand::SetLookSettingsCommand(LookSettings look) : look_(std::move(look)) {}

std::string SetLookSettingsCommand::name() const
{
    return "Change look settings";
}

// Stub until the surface finish stream: changes nothing.
Status SetLookSettingsCommand::apply(Project& project)
{
    (void)project;
    return {};
}

void SetLookSettingsCommand::undo(Project& project)
{
    (void)project;
}

unsigned SetLookSettingsCommand::changes() const
{
    return Change::Settings;
}

}

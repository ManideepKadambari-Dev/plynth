#include "plynth/core/commands/LookSettingsCommands.h"

#include <utility>

namespace plynth {

SetLookSettingsCommand::SetLookSettingsCommand(LookSettings look, int mergeKey) : look_(std::move(look)), mergeKey_(mergeKey) {}

std::string SetLookSettingsCommand::name() const
{
    return "Change look settings";
}

// Checks the settings and replaces the project's, keeping the old ones for undo.
Status SetLookSettingsCommand::apply(Project& project)
{
    if (Status s = checkLookSettings(look_, "/look"); !s.ok()) return s;
    previous_ = project.settings.look;
    project.settings.look = look_;
    return {};
}

// Puts the old settings back.
void SetLookSettingsCommand::undo(Project& project)
{
    project.settings.look = previous_;
}

unsigned SetLookSettingsCommand::changes() const
{
    return Change::Settings;
}

// Folds the next change with the same non zero key into this one.
bool SetLookSettingsCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetLookSettingsCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_) return false;
    look_ = other->look_;
    return true;
}

}

#include "plynth/core/commands/LightingCommands.h"

#include "plynth/core/Lighting.h"

#include <utility>

namespace plynth {

SetLightingCommand::SetLightingCommand(Lighting lighting, int mergeKey) : lighting_(lighting), mergeKey_(mergeKey) {}

std::string SetLightingCommand::name() const
{
    return "Change sun and sky";
}

// Checks the settings and replaces the project's, keeping the old ones for undo.
Status SetLightingCommand::apply(Project& project)
{
    if (const Status s = checkLighting(lighting_); !s.ok()) return s;
    previous_ = project.settings.lighting;
    project.settings.lighting = lighting_;
    return {};
}

// Puts the old settings back.
void SetLightingCommand::undo(Project& project)
{
    project.settings.lighting = previous_;
}

unsigned SetLightingCommand::changes() const
{
    return Change::Settings;
}

// Folds the next change with the same non zero key into this one, so a drag undoes in one step.
bool SetLightingCommand::mergeWith(const Command& next)
{
    const auto* other = dynamic_cast<const SetLightingCommand*>(&next);
    if (!other || mergeKey_ == 0 || other->mergeKey_ != mergeKey_) return false;
    lighting_ = other->lighting_;
    return true;
}

}

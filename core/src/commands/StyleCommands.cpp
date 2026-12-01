#include "plynth/core/commands/StyleCommands.h"

#include <utility>

namespace plynth {

ApplyStyleCommand::ApplyStyleCommand(Style style, StyleApplyOptions options) : style_(std::move(style)), options_(options) {}

std::string ApplyStyleCommand::name() const
{
    return "Apply style " + style_.name;
}

// Keeps a copy of the project, then puts the style on it.
Status ApplyStyleCommand::apply(Project& project)
{
    Project before = project;
    if (const Status s = applyStyle(project, style_, options_); !s.ok()) return s;
    previous_ = std::move(before);
    return {};
}

// Puts the old project back.
void ApplyStyleCommand::undo(Project& project)
{
    project = previous_;
}

unsigned ApplyStyleCommand::changes() const
{
    return Change::Settings | Change::Walls | Change::Rooms | Change::Openings | Change::Roofs | Change::Stairs | Change::Outdoor;
}

}

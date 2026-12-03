#include "plynth/core/QualityTargets.h"

#include <utility>

namespace plynth {

// Stub until the quality target stream: no target is kept yet.
bool registerQualityTarget(QualityTarget target)
{
    (void)target;
    return false;
}

QualityTargetRegistrar::QualityTargetRegistrar(QualityTarget target)
{
    registerQualityTarget(std::move(target));
}

const QualityTarget* findQualityTarget(std::string_view id)
{
    (void)id;
    return nullptr;
}

std::vector<const QualityTarget*> allQualityTargets()
{
    return {};
}

SetQualityTargetCommand::SetQualityTargetCommand(std::string id) : id_(std::move(id)) {}

std::string SetQualityTargetCommand::name() const
{
    return "Set quality target";
}

// Stub until the quality target stream: changes nothing.
Status SetQualityTargetCommand::apply(Project& project)
{
    (void)project;
    return {};
}

void SetQualityTargetCommand::undo(Project& project)
{
    (void)project;
}

unsigned SetQualityTargetCommand::changes() const
{
    return Change::Settings;
}

}

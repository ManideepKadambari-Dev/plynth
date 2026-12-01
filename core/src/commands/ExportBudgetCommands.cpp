#include "plynth/core/commands/ExportBudgetCommands.h"

namespace plynth {

SetExportBudgetCommand::SetExportBudgetCommand(ExportBudget budget) : budget_(budget) {}

std::string SetExportBudgetCommand::name() const
{
    return "Change game budget";
}

// Checks the budget and replaces the project's one.
Status SetExportBudgetCommand::apply(Project& project)
{
    if (const Status s = checkExportBudget(budget_); !s.ok()) return s;
    previous_ = project.settings.budget;
    project.settings.budget = budget_;
    return {};
}

// Puts the old budget back.
void SetExportBudgetCommand::undo(Project& project)
{
    project.settings.budget = previous_;
}

unsigned SetExportBudgetCommand::changes() const
{
    return Change::Settings;
}

}

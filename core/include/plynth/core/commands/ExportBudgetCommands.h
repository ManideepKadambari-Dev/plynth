#pragma once

#include "../Command.h"
#include "../ExportBudget.h"

#include <string>

namespace plynth {

// Replaces the project's game budget (ExportBudget.h). InvalidValue for what checkExportBudget refuses.
class SetExportBudgetCommand : public Command {
public:
    explicit SetExportBudgetCommand(ExportBudget budget);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Settings.
    unsigned changes() const override;

private:
    ExportBudget budget_;
    ExportBudget previous_;
};

}

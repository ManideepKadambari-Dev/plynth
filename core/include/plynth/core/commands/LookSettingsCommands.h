#pragma once

#include "../Command.h"
#include "../LookSettings.h"

#include <string>

namespace plynth {

// Sets the project's look settings (LookSettings.h): weathering, bevel, weighted normals and tiling breakup. One undo
// step. InvalidValue for what checkLookSettings refuses. Changes with the same non zero mergeKey merge into one
// undo step, so stepping a number in the app is one step.
class SetLookSettingsCommand : public Command {
public:
    explicit SetLookSettingsCommand(LookSettings look, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Settings.
    unsigned changes() const override;
    bool mergeWith(const Command& next) override;

private:
    LookSettings look_;
    int mergeKey_;
    LookSettings previous_;
};

}

#pragma once

#include "../Command.h"
#include "../LookSettings.h"

#include <string>

namespace plynth {

// Sets the project's look settings (LookSettings.h): weathering, bevel, weighted normals and tiling breakup. One undo
// step. InvalidValue for what checkLookSettings refuses.
class SetLookSettingsCommand : public Command {
public:
    explicit SetLookSettingsCommand(LookSettings look);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Settings.
    unsigned changes() const override;

private:
    LookSettings look_;
    LookSettings previous_;
};

}

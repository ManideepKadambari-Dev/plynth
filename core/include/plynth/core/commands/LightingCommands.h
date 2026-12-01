#pragma once

#include "../Command.h"

#include <string>

namespace plynth {

// Replaces the project's sun and sky settings (Lighting.h). InvalidValue for what checkLighting refuses. Changes
// with the same non zero mergeKey merge into one undo step, so dragging the time slider is one step.
class SetLightingCommand : public Command {
public:
    explicit SetLightingCommand(Lighting lighting, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Settings.
    unsigned changes() const override;
    bool mergeWith(const Command& next) override;

private:
    Lighting lighting_;
    int mergeKey_;
    Lighting previous_;
};

}

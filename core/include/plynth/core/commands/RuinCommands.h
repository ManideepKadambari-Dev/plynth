#pragma once

#include "../Command.h"
#include "../Ruins.h"

#include <optional>
#include <string>

namespace plynth {

// Sets the plan's ruin (Ruins.h), or takes it away when ruin is empty, in one undo step. InvalidValue for what
// checkRuin or checkPartAssetValues refuses. Changes with the same non zero mergeKey merge into one undo step, so
// dragging the amount is one change.
class SetRuinCommand : public Command {
public:
    explicit SetRuinCommand(std::optional<Ruin> ruin, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Roofs: the ruin is a setting of the whole building, as the roof default is.
    unsigned changes() const override;
    bool mergeWith(const Command& next) override;

private:
    std::optional<Ruin> ruin_;
    std::optional<Ruin> previous_;
    int mergeKey_;
};

}

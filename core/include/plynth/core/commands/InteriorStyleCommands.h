#pragma once

#include "../Command.h"

#include <optional>
#include <string>

namespace plynth {

// Applies an interior style (InteriorStyles.h) to one room, or to every room and the building when room is empty, as
// one undo step. NotFound for an unknown room or style.
class ApplyInteriorStyleCommand : public Command {
public:
    ApplyInteriorStyleCommand(std::optional<Id> room, std::string styleId);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Rooms, Lights and Settings.
    unsigned changes() const override;

private:
    std::optional<Id> room_;
    std::string styleId_;
    Project before_;
};

}

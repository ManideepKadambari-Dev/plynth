#pragma once

#include "../Command.h"
#include "../InteriorStyles.h"

#include <optional>
#include <string>

namespace plynth {

// Applies an interior style (InteriorStyles.h) to one room, or to every room and the building when room is empty, as
// one undo step. NotFound for an unknown room or style. The id form looks the style up among the samples
// (sampleInteriorStyles); the style form takes one already read, for example one of the library's own.
class ApplyInteriorStyleCommand : public Command {
public:
    ApplyInteriorStyleCommand(std::optional<Id> room, std::string styleId);
    ApplyInteriorStyleCommand(std::optional<Id> room, InteriorStyle style);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Rooms, Lights and Settings, and for the building the rest of the content (window fills, ruin).
    unsigned changes() const override;

private:
    std::optional<Id> room_;
    std::string styleId_;
    Project before_;
    std::optional<InteriorStyle> style_;
    Project after_;
    bool done_ = false;
};

}

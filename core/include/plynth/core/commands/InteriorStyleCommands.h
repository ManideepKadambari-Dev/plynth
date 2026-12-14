#pragma once

#include "../Command.h"
#include "../InteriorStyles.h"

#include <optional>
#include <string>

namespace plynth {

// Applies an interior style (InteriorStyles.h) to one room, to the rooms of one floor, or to every room and the
// building, as one undo step, keeping the values the user set by hand. NotFound for an unknown room, floor or style.
// The id form looks the style up among the samples (sampleInteriorStyles); the style forms take one already read, for
// example one of the library's own. Every form knows the samples as earlier styles; the options form adds the ones
// given in options.earlier (the library's own) and can furnish empty rooms.
class ApplyInteriorStyleCommand : public Command {
public:
    ApplyInteriorStyleCommand(std::optional<Id> room, std::string styleId);
    ApplyInteriorStyleCommand(std::optional<Id> room, InteriorStyle style);
    ApplyInteriorStyleCommand(InteriorStyle style, InteriorApplyOptions options);

    // What the first apply did: the rooms styled, the values kept, the lights changed and the rooms furnished.
    const InteriorApplyReport& report() const { return report_; }

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Rooms, Lights and Settings for a room or a floor, with Items when it furnishes; for the building the rest of the
    // content (window fills, ruin) as well.
    unsigned changes() const override;

private:
    std::string styleId_;
    InteriorApplyOptions options_;
    Project before_;
    std::optional<InteriorStyle> style_;
    Project after_;
    InteriorApplyReport report_;
    bool done_ = false;
};

}

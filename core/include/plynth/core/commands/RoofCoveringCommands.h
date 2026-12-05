#pragma once

#include "../Command.h"

#include <optional>
#include <string>

namespace plynth {

// Checks a covering a command would set: the values checkRoofCoveringValues (RoofCoverings.h) accepts and a
// registered covering type. InvalidValue with a plain sentence.
Status checkRoofCoveringChoice(const RoofCovering& covering);

// Sets or takes off the covering (issue 143, RoofSettings::covering) of the plan's roof default (target "default")
// or of a roof section entry (target its id). Every other roof setting stays. NotFound for an unknown entry, and
// whatever checkRoofCoveringChoice refuses.
class SetRoofCoveringCommand : public Command {
public:
    SetRoofCoveringCommand(Id target, std::optional<RoofCovering> covering);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Roofs.
    unsigned changes() const override;
    // The entry's floor; empty for the default.
    Id floorId() const override;

private:
    Id target_;
    std::optional<RoofCovering> covering_;
    std::optional<RoofCovering> previous_;
    Id floor_;
};

}

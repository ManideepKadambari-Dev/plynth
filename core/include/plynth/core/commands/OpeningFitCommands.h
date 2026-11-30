#pragma once

#include "../Command.h"

#include <optional>
#include <string>

namespace plynth {

// How a door or window sits in its opening: the fit of its catalog asset, Plynth's frame and trim, and its depth
// in the wall (Plan.h, plan format 9).
struct OpeningFitting {
    OpeningFit fit = OpeningFit::Stretch;
    OpeningTrim trim;
    std::optional<double> depth;

    bool operator==(const OpeningFitting&) const = default;
};

// Sets the fitting of an opening. NotFound for an unknown opening, InvalidValue for what checkOpeningFitting
// (OpeningAssets.h) refuses. Changes with the same non zero mergeKey and opening merge into one undo step, so a
// depth slider drag is one step.
class SetOpeningFittingCommand : public Command {
public:
    SetOpeningFittingCommand(Id openingId, OpeningFitting fitting, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Openings.
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id openingId_;
    OpeningFitting fitting_;
    int mergeKey_;
    Id floorId_;
    OpeningFitting previous_;
};

}

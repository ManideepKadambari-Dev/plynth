#pragma once

#include "../Command.h"

#include <optional>
#include <string>

namespace plynth {

// Floors below ground (issue 21, plan format 8 Plan::groundFloor). Levels: the ground floor is at 0 and each
// floor below it is one floor rise (its own ceiling height plus slab thickness) lower than the floor above it, so
// a basement's level is below 0 (floorElevations, BuildGeometry.h). A stair from a basement climbs to the floor
// above it as any stair does. A ramp is the stair type "ramp" (core/src/stairs/types/RampStair.cpp): one sloped
// solid instead of steps, at most kMaxRampSlope, its length worked out from the rise.

inline constexpr double kMaxRampSlope = 0.15; // rise over run; a garage ramp

// Sets which floor is at ground level (empty: the lowest). NotFound for an unknown floor. Floors keep their
// heights; every level changes by the same amount.
class SetGroundFloorCommand : public Command {
public:
    explicit SetGroundFloorCommand(std::optional<Id> floorId);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Floors.
    unsigned changes() const override;

private:
    std::optional<Id> groundFloor_;
    std::optional<Id> previous_;
};

}

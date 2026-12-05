#pragma once

#include "../Command.h"
#include "../Plan.h"

#include <optional>
#include <string>

namespace plynth {

// Sets or clears the half-timber framing of a wall (HalfTimber.h). Empty timber clears it. NotFound for an unknown
// wall or a pattern that is not registered, InvalidValue when checkHalfTimberValues or checkPartAssetValues refuses
// the values. The framing is kept on a wall that is not solid; the build leaves it out and says so.
class SetWallHalfTimberCommand : public Command {
public:
    SetWallHalfTimberCommand(Id wallId, std::optional<HalfTimber> timber);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Walls.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id wallId_;
    std::optional<HalfTimber> timber_;
    Id floorId_;
    std::optional<HalfTimber> previous_;
};

}

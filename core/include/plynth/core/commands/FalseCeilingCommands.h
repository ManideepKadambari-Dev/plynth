#pragma once

#include "../Command.h"

#include <optional>
#include <string>
#include <vector>

namespace plynth {

// Sets or clears the false ceiling of a room (FalseCeilings.h). The asset of a false ceiling is swapped with
// SetPartAssetCommand (PartAssetCommands.h, role "false_ceiling"); this command sets it too when the values carry
// one. NotFound for an unknown room, InvalidValue for an unknown style, a value checkFalseCeilingValues refuses, or a
// drop that leaves the underside less than 1.8 metres above the floor. Changes with the same non zero mergeKey and
// room merge into one undo step.
class SetFalseCeilingCommand : public Command {
public:
    SetFalseCeilingCommand(Id roomId, std::optional<FalseCeiling> ceiling, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Rooms, and the items hung from the ceiling.
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id roomId_;
    std::optional<FalseCeiling> ceiling_;
    int mergeKey_;
    Id floorId_;
    std::optional<FalseCeiling> previous_;
    std::vector<Item> ceilingItems_; // the ceiling items that followed the new ceiling, as they were
};

// Checks a false ceiling for a room on a floor as SetFalseCeilingCommand does.
Status checkFalseCeiling(const Floor& floor, const FalseCeiling& ceiling);

}

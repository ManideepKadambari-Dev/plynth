#pragma once

#include "../Command.h"
#include "RemoveObjectCommands.h"

#include <string>

namespace plynth {

// Floor voids (FloorVoids.h). The removal is RemoveFloorVoidCommand in RemoveObjectCommands.h. The post and panel
// assets of a void are swapped with SetPartAssetCommand (PartAssetCommands.h, roles "post" and "panel").

// Adds a void to a floor (its id is ignored; the new one is newId with kFloorVoidIdPrefix, the same on redo).
// NotFound for an unknown floor, and whatever checkFloorVoid refuses.
class AddFloorVoidCommand : public Command {
public:
    AddFloorVoidCommand(Id floorId, FloorVoid floorVoid);

    // The id of the new void. Empty until apply has succeeded once.
    const Id& newFloorVoidId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Rooms.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    FloorVoid void_;
};

// Replaces every value of a void except its id. Changes with the same non zero mergeKey and void merge into one undo
// step, so the app gives each drag its own key. NotFound, and whatever checkFloorVoid refuses.
class SetFloorVoidCommand : public Command {
public:
    SetFloorVoidCommand(Id voidId, FloorVoid values, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Rooms.
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id voidId_;
    FloorVoid values_;
    int mergeKey_;
    Id floorId_;
    FloorVoid previous_;
};

}

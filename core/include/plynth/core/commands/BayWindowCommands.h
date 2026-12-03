#pragma once

#include "../Command.h"
#include "RemoveObjectCommands.h"

#include <string>

namespace plynth {

// Bay windows (BayWindows.h). The removal is RemoveBayWindowCommand in RemoveObjectCommands.h. The asset of a bay is
// swapped with SetPartAssetCommand (PartAssetCommands.h, role "bay"), which clears the look when the asset changes.

// Adds a bay window to a floor (its id is ignored; the new one is newId with kBayWindowIdPrefix, the same on redo).
// NotFound for an unknown floor, and whatever checkBayWindow refuses.
class AddBayWindowCommand : public Command {
public:
    AddBayWindowCommand(Id floorId, BayWindow bay);

    // The id of the new bay window. Empty until apply has succeeded once.
    const Id& newBayWindowId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    BayWindow bay_;
};

// Replaces every value of a bay window except its id. Changes with the same non zero mergeKey and bay merge into one
// undo step, so the app gives each drag its own key. NotFound, and whatever checkBayWindow refuses.
class SetBayWindowCommand : public Command {
public:
    SetBayWindowCommand(Id bayId, BayWindow values, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id bayId_;
    BayWindow values_;
    int mergeKey_;
    Id floorId_;
    BayWindow previous_;
};

}

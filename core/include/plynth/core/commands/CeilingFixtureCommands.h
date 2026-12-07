#pragma once

#include "../Command.h"
#include "RemoveObjectCommands.h"

#include <string>

namespace plynth {

// Ceiling fixture sets (CeilingFixtures.h). The removal is RemoveFixtureSetCommand in RemoveObjectCommands.h. The
// asset of a set is swapped with SetPartAssetCommand (PartAssetCommands.h, role "fixture").

// Adds a fixture set to a floor (its id is ignored; the new one is newId with kFixtureSetIdPrefix, the same on
// redo). NotFound for an unknown floor or a room that is not on it, and whatever checkFixtureSetValues refuses.
class AddFixtureSetCommand : public Command {
public:
    AddFixtureSetCommand(Id floorId, FixtureSet set);

    // The id of the new set. Empty until apply has succeeded once.
    const Id& newFixtureSetId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Lights.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    FixtureSet set_;
};

// Replaces every value of a fixture set except its id. Changes with the same non zero mergeKey and set merge into
// one undo step. NotFound, and whatever AddFixtureSetCommand refuses.
class SetFixtureSetCommand : public Command {
public:
    SetFixtureSetCommand(Id setId, FixtureSet values, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Lights.
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id setId_;
    FixtureSet values_;
    int mergeKey_;
    Id floorId_;
    FixtureSet previous_;
};

}

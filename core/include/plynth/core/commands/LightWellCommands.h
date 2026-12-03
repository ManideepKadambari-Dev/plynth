#pragma once

#include "../Command.h"
#include "RemoveObjectCommands.h"

#include <string>

namespace plynth {

// Light wells (BelowGround.h). The removal is RemoveLightWellCommand in RemoveObjectCommands.h.

// Adds a light well to a floor (its id is ignored; the new one is newId with kLightWellIdPrefix, the same on redo).
// NotFound for an unknown floor, and whatever checkLightWell refuses. A floor that is not below ground is allowed:
// the build leaves the well out and says why.
class AddLightWellCommand : public Command {
public:
    AddLightWellCommand(Id floorId, LightWell well);

    const Id& newLightWellId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    LightWell well_;
};

// Replaces every value of a light well except its id. Same mergeKey rule as SetDeckCommand. NotFound, checkLightWell.
class SetLightWellCommand : public Command {
public:
    SetLightWellCommand(Id wellId, LightWell values, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id wellId_;
    LightWell values_;
    int mergeKey_;
    Id floorId_;
    LightWell previous_;
};

}

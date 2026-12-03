#pragma once

#include "../Command.h"
#include "RemoveObjectCommands.h"

#include <cstddef>
#include <string>

namespace plynth {

// Awnings (Awnings.h). The removal is RemoveAwningCommand in RemoveObjectCommands.h.

// Adds an awning to a floor (its id is ignored; the new one is newId with kAwningIdPrefix, the same on redo).
// NotFound for an unknown floor or a wall that is not on it, and whatever checkAwning refuses.
class AddAwningCommand : public Command {
public:
    AddAwningCommand(Id floorId, Awning awning);

    const Id& newAwningId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    Awning awning_;
};

// Replaces every value of an awning except its id. Same mergeKey rule as SetDeckCommand. NotFound, checkAwning.
class SetAwningCommand : public Command {
public:
    SetAwningCommand(Id awningId, Awning values, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id awningId_;
    Awning values_;
    int mergeKey_;
    Id floorId_;
    Awning previous_;
};

}

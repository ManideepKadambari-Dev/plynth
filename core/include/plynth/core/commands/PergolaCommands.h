#pragma once

#include "../Command.h"
#include "RemoveObjectCommands.h"

#include <string>

namespace plynth {

// The Add and Set commands of the Pergola object (Pergolas.h). The removal is in RemoveObjectCommands.h.

// Adds a pergola to a floor (its id is ignored; the new one is newId with kPergolaIdPrefix, the same on redo).
// NotFound for an unknown floor, and whatever checkPergola refuses.
class AddPergolaCommand : public Command {
public:
    AddPergolaCommand(Id floorId, Pergola pergola);

    const Id& newPergolaId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    Pergola pergola_;
};

// Replaces every value of a pergola except its id. Changes with the same non zero mergeKey and pergola merge into
// one undo step, so dragging a slider is one step. NotFound, checkPergola.
class SetPergolaCommand : public Command {
public:
    SetPergolaCommand(Id pergolaId, Pergola values, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id pergolaId_;
    Pergola values_;
    int mergeKey_;
    Id floorId_;
    Pergola previous_;
};

}

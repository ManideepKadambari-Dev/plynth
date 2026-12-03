#pragma once

#include "../Command.h"
#include "RemoveObjectCommands.h"

#include <string>

namespace plynth {

// The Add and Set commands of the Column object (Columns.h). The removal is in RemoveObjectCommands.h.

// Adds a column to a floor (its id is ignored; the new one is newId with kColumnIdPrefix, the same on redo).
// NotFound for an unknown floor, and whatever checkColumn refuses.
class AddColumnCommand : public Command {
public:
    AddColumnCommand(Id floorId, Column column);

    const Id& newColumnId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    Column column_;
};

// Replaces every value of a column except its id, which also moves it. Changes with the same non zero mergeKey and
// column merge into one undo step, so dragging a column is one step. NotFound, checkColumn.
class SetColumnCommand : public Command {
public:
    SetColumnCommand(Id columnId, Column values, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id columnId_;
    Column values_;
    int mergeKey_;
    Id floorId_;
    Column previous_;
};

}

#pragma once

#include "../Command.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace plynth {

// Flats (Flats.h).

// Adds a flat to a floor (its id is ignored; the new one is newId with kFlatIdPrefix, the same on redo).
// NotFound for an unknown floor, room or door, AlreadyExists for a room another flat has, and whatever
// checkFlatValues refuses.
class AddFlatCommand : public Command {
public:
    AddFlatCommand(Id floorId, Flat flat);

    const Id& newFlatId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    Flat flat_;
};

// Replaces every value of a flat except its id: the name, the rooms and the front door. This is how a flat is
// renamed, gets rooms or loses them, and gets its front door. NotFound for an unknown flat, checkFlatValues.
class SetFlatCommand : public Command {
public:
    SetFlatCommand(Id flatId, Flat values);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id flatId_;
    Flat values_;
    Id floorId_;
    Flat previous_;
};

// Removes a flat. Its rooms and door stay. NotFound for an unknown flat.
class RemoveFlatCommand : public Command {
public:
    explicit RemoveFlatCommand(Id flatId);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id flatId_;
    Id floorId_;
    Flat removed_;
    std::size_t index_ = 0;
};

}

#pragma once

#include "../Command.h"

#include <cstddef>
#include <string>

namespace plynth {

// Canopies (SlatScreens.h).

// Adds a screen to a floor (its id is ignored; the new one is newId with kSlatScreenIdPrefix, the same on redo).
// NotFound for an unknown floor or a wall that is not on it, and whatever checkSlatScreen refuses.
class AddSlatScreenCommand : public Command {
public:
    AddSlatScreenCommand(Id floorId, SlatScreen screen);

    const Id& newSlatScreenId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    SlatScreen screen_;
};

// Replaces every value of a screen except its id. Same mergeKey rule as SetDeckCommand. NotFound, checkSlatScreen.
class SetSlatScreenCommand : public Command {
public:
    SetSlatScreenCommand(Id screenId, SlatScreen values, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id screenId_;
    SlatScreen values_;
    int mergeKey_;
    Id floorId_;
    SlatScreen previous_;
};

// Removes a screen. NotFound for an unknown screen.
class RemoveSlatScreenCommand : public Command {
public:
    explicit RemoveSlatScreenCommand(Id screenId);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id screenId_;
    Id floorId_;
    SlatScreen removed_;
    std::size_t index_ = 0;
};

}

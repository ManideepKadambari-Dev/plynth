#pragma once

#include "../Command.h"

#include <cstddef>
#include <optional>
#include <string>

namespace plynth {

// Cladding zones and opening fills (Facade.h).

// Adds a cladding zone to a wall (its id is ignored; newId with kCladdingIdPrefix, the same on redo). NotFound
// for an unknown wall, and whatever checkCladding refuses.
class AddCladdingCommand : public Command {
public:
    AddCladdingCommand(Id wallId, CladdingZone zone);

    const Id& newCladdingId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Walls.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id wallId_;
    CladdingZone zone_;
    Id floorId_;
};

// Replaces every value of a zone except its id and wall (the side may change). Changes with the same non zero
// mergeKey and zone merge into one undo step, for a drag in the wall view. NotFound, checkCladding.
class SetCladdingCommand : public Command {
public:
    SetCladdingCommand(Id zoneId, CladdingZone values, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Walls.
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id zoneId_;
    CladdingZone values_;
    int mergeKey_;
    Id floorId_;
    CladdingZone previous_;
};

// Removes a zone. NotFound.
class RemoveCladdingCommand : public Command {
public:
    explicit RemoveCladdingCommand(Id zoneId);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Walls.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id zoneId_;
    Id floorId_;
    Id wallId_;
    CladdingZone removed_;
    std::size_t index_ = 0;
};

// Sets the fill of an opening (empty for the type's own). NotFound, and checkOpeningFill against the opening's
// type.
class SetOpeningFillCommand : public Command {
public:
    SetOpeningFillCommand(Id openingId, std::optional<std::string> fill);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Openings.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id openingId_;
    std::optional<std::string> fill_;
    Id floorId_;
    std::optional<std::string> previous_;
};

}

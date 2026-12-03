#pragma once

#include "../Command.h"
#include "RemoveObjectCommands.h"

#include <optional>
#include <string>

namespace plynth {

// Bands, cornices and opening surrounds (FacadeTrim.h). The removal of a band is in RemoveObjectCommands.h.

// Adds a band or cornice to a floor (its id is ignored; the new one is newId with kBandIdPrefix, the same on
// redo). NotFound for an unknown floor or a wall that is not on it, InvalidValue for what checkBand refuses.
class AddBandCommand : public Command {
public:
    AddBandCommand(Id floorId, FacadeBand band);

    // The id of the new band. Empty until apply has succeeded once.
    const Id& newBandId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    FacadeBand band_;
};

// Replaces every value of a band except its id. Changes with the same non zero mergeKey and band merge into one
// undo step. NotFound for an unknown band or a wall that is not on its floor, InvalidValue as checkBand.
class SetBandCommand : public Command {
public:
    SetBandCommand(Id bandId, FacadeBand values, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor.
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id bandId_;
    FacadeBand values_;
    int mergeKey_;
    Id floorId_;
    FacadeBand previous_;
};

// Gives an opening a surround, or takes it away when surround is empty. NotFound for an unknown opening,
// InvalidValue for what checkSurroundValues refuses. Merges like SetBandCommand, so a slider drag is one step.
class SetOpeningSurroundCommand : public Command {
public:
    SetOpeningSurroundCommand(Id openingId, std::optional<OpeningSurround> surround, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Openings and Outdoor.
    unsigned changes() const override;
    Id floorId() const override;
    bool mergeWith(const Command& next) override;

private:
    Id openingId_;
    std::optional<OpeningSurround> surround_;
    int mergeKey_;
    Id floorId_;
    std::optional<OpeningSurround> previous_;
};

}

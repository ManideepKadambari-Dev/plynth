#pragma once

#include "../Command.h"

#include <cstddef>
#include <string>

namespace plynth {

// Projecting frames over a range of floors (FacadeTrim.h, Plan.h FacadeFrame). Every command checks the frame with
// checkFrame (FacadeTrim.h) before it changes anything.

// Adds a frame to the plan (its id is ignored; the new one is newId with kFrameIdPrefix, the same on redo).
// NotFound for an unknown floor or a wall that is not on fromFloor, InvalidValue for a bad value or floors in the
// wrong order.
class AddFrameCommand : public Command {
public:
    explicit AddFrameCommand(FacadeFrame frame);

    // The id of the new frame. Empty until apply has succeeded once.
    const Id& newFrameId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Outdoor and Walls.
    unsigned changes() const override;

private:
    FacadeFrame frame_;
};

// Replaces every value of a frame except its id. Changes with the same non zero mergeKey and frame merge into one
// undo step. NotFound for an unknown frame, otherwise as AddFrameCommand.
class SetFrameCommand : public Command {
public:
    SetFrameCommand(Id frameId, FacadeFrame values, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    bool mergeWith(const Command& next) override;

private:
    Id frameId_;
    FacadeFrame values_;
    int mergeKey_;
    FacadeFrame previous_;
};

// Removes a frame. NotFound for an unknown frame. Undo puts it back at the same place in the list.
class RemoveFrameCommand : public Command {
public:
    explicit RemoveFrameCommand(Id frameId);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;

private:
    Id frameId_;
    FacadeFrame removed_;
    std::size_t index_ = 0;
};

}

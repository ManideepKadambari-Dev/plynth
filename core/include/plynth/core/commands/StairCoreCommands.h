#pragma once

#include "../Command.h"

#include <cstddef>
#include <string>

namespace plynth {

// Stair cores (StairCores.h).

// Adds a core to the plan (its id is ignored; the new one is newId with kStairCoreIdPrefix, the same on redo).
// InvalidValue for whatever checkStairCore refuses, an outline that crosses itself, or a lowest floor above the
// highest. NotFound for a floor that is not in the plan.
class AddStairCoreCommand : public Command {
public:
    explicit AddStairCoreCommand(StairCore core);

    const Id& newStairCoreId() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;

private:
    StairCore core_;
};

// Replaces every value of a core except its id. Same checks as AddStairCoreCommand, NotFound for an unknown core.
// Changes with the same non zero mergeKey and core merge into one undo step.
class SetStairCoreCommand : public Command {
public:
    SetStairCoreCommand(Id coreId, StairCore values, int mergeKey = 0);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    bool mergeWith(const Command& next) override;

private:
    Id coreId_;
    StairCore values_;
    int mergeKey_;
    StairCore previous_;
};

// Removes a core. NotFound for an unknown core.
class RemoveStairCoreCommand : public Command {
public:
    explicit RemoveStairCoreCommand(Id coreId);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;

private:
    Id coreId_;
    StairCore removed_;
    std::size_t index_ = 0;
};

}

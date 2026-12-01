#pragma once

#include "../Command.h"
#include "../detection/PlanSymbols.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace plynth {

// Accepts symbol proposals (detection/PlanSymbols.h): turns them into ordinary items, railings and stairs of a
// floor, as one undo step named "Accept symbols". It uses the commands the user would use by hand: PlaceItemCommand,
// AddRailingCommand and AddStairCommand.
// Takes the result as detected, measured from the image's corner. On the first apply it makes its own copy in plan
// coordinates with symbolsOnPlan, runs markExistingSymbols on that against the floor as it is then, and builds its
// steps:
// - Each New, accepted piece of furniture that has an asset becomes an item of that asset at its centre, with its
//   rotation and its size. A piece with no asset (a kind the library has none of, or a plain footprint) is skipped:
//   the user picks an asset for it first.
// - Each New, accepted railing becomes a railing with the proposed points, height and style, with no host deck.
// - Each New, accepted stair becomes a straight stair at its start with its rotation and its width, kept within the
//   plan's range. A stair on the top floor is refused by AddStairCommand, as when placed by hand, and skipped.
// Anything a command refuses is skipped and counted. Redo replays the same steps, so the ids are the same.
// NotFound for an unknown floor. InvalidValue when the proposals have an error status, were cancelled or break
// checkSymbolProposals. AlreadyExists when nothing would be added.
class ApplySymbolsCommand : public Command {
public:
    ApplySymbolsCommand(Id floorId, SymbolProposals proposals);

    // What the first apply did. Empty before it has succeeded once.
    const std::vector<Id>& itemIds() const;
    const std::vector<Id>& railingIds() const;
    const std::vector<Id>& stairIds() const;
    std::size_t skippedFurniture() const; // Existing, unticked, without an asset or refused
    std::size_t skippedRailings() const;
    std::size_t skippedStairs() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    // Items, Stairs and Outdoor.
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    SymbolProposals proposals_;
    std::vector<Id> itemIds_;
    std::vector<Id> railingIds_;
    std::vector<Id> stairIds_;
    std::size_t skippedFurniture_ = 0;
    std::size_t skippedRailings_ = 0;
    std::size_t skippedStairs_ = 0;
    std::vector<std::unique_ptr<Command>> steps_;
};

}

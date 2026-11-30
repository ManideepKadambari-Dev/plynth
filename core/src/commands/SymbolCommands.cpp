#include "plynth/core/commands/SymbolCommands.h"

#include "plynth/core/Stairs.h"
#include "plynth/core/commands/ItemCommands.h"
#include "plynth/core/commands/RailingCommands.h"
#include "plynth/core/commands/StairCommands.h"

#include <algorithm>
#include <utility>

namespace plynth {

ApplySymbolsCommand::ApplySymbolsCommand(Id floorId, SymbolProposals proposals)
    : floorId_(std::move(floorId)), proposals_(std::move(proposals))
{
}

const std::vector<Id>& ApplySymbolsCommand::itemIds() const
{
    return itemIds_;
}

const std::vector<Id>& ApplySymbolsCommand::railingIds() const
{
    return railingIds_;
}

const std::vector<Id>& ApplySymbolsCommand::stairIds() const
{
    return stairIds_;
}

std::size_t ApplySymbolsCommand::skippedFurniture() const
{
    return skippedFurniture_;
}

std::size_t ApplySymbolsCommand::skippedRailings() const
{
    return skippedRailings_;
}

std::size_t ApplySymbolsCommand::skippedStairs() const
{
    return skippedStairs_;
}

std::string ApplySymbolsCommand::name() const
{
    return "Accept symbols";
}

// Adds the items, railings and stairs one by one on the first call, and replays the same steps for redo.
Status ApplySymbolsCommand::apply(Project& project)
{
    Floor* floor = findFloor(project.plan, floorId_);
    if (!floor) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");

    if (!steps_.empty()) {
        for (std::size_t i = 0; i < steps_.size(); ++i) {
            const Status s = steps_[i]->apply(project);
            if (!s.ok()) {
                for (std::size_t j = i; j-- > 0;) steps_[j]->undo(project);
                return s;
            }
        }
        return {};
    }

    if (!proposals_.status.ok()) {
        return fail(ErrorCode::InvalidValue, "The detection did not succeed: " + proposals_.status.message);
    }
    if (proposals_.cancelled) return fail(ErrorCode::InvalidValue, "The detection was stopped before it finished.");
    if (const Status s = checkSymbolProposals(proposals_); !s.ok()) return s;

    SymbolProposals marked = symbolsOnPlan(*floor, proposals_);
    markExistingSymbols(*floor, marked);

    std::vector<std::unique_ptr<Command>> steps;
    std::vector<Id> itemIds;
    std::vector<Id> railingIds;
    std::vector<Id> stairIds;
    std::size_t skippedFurniture = 0;
    std::size_t skippedRailings = 0;
    std::size_t skippedStairs = 0;

    for (const ProposedFurniture& f : marked.furniture) {
        if (f.state != ProposalState::New || !f.accepted || f.asset.empty()) {
            ++skippedFurniture;
            continue;
        }
        Item item;
        item.asset = f.asset;
        item.x = f.centre.x;
        item.y = f.centre.y;
        item.rotation = f.rotation;
        item.size = {f.width, f.depth, f.height};
        auto place = std::make_unique<PlaceItemCommand>(floorId_, item);
        if (!place->apply(project).ok()) {
            ++skippedFurniture;
            continue;
        }
        itemIds.push_back(place->itemId());
        steps.push_back(std::move(place));
    }

    for (const ProposedRailing& r : marked.railings) {
        if (r.state != ProposalState::New || !r.accepted) {
            ++skippedRailings;
            continue;
        }
        Railing railing;
        for (const Vec2& p : r.points) railing.points.push_back({p.x, p.y});
        railing.closed = r.closed;
        railing.height = r.height;
        railing.style = r.style;
        auto add = std::make_unique<AddRailingCommand>(floorId_, railing);
        if (!add->apply(project).ok()) {
            ++skippedRailings;
            continue;
        }
        railingIds.push_back(add->newRailingId());
        steps.push_back(std::move(add));
    }

    for (const ProposedStair& s : marked.stairs) {
        if (s.state != ProposalState::New || !s.accepted) {
            ++skippedStairs;
            continue;
        }
        Stair stair;
        stair.x = s.start.x;
        stair.y = s.start.y;
        stair.rotation = s.rotation;
        stair.width = std::clamp(s.width, kMinStairWidth, kMaxStairWidth);
        auto add = std::make_unique<AddStairCommand>(floorId_, stair);
        if (!add->apply(project).ok()) {
            ++skippedStairs;
            continue;
        }
        stairIds.push_back(add->newStairId());
        steps.push_back(std::move(add));
    }

    if (steps.empty()) {
        return fail(ErrorCode::AlreadyExists,
                    "There is nothing new to add. The floor already has these symbols, or none can be placed yet.");
    }
    steps_ = std::move(steps);
    itemIds_ = std::move(itemIds);
    railingIds_ = std::move(railingIds);
    stairIds_ = std::move(stairIds);
    skippedFurniture_ = skippedFurniture;
    skippedRailings_ = skippedRailings;
    skippedStairs_ = skippedStairs;
    return {};
}

// Undoes the steps in reverse order.
void ApplySymbolsCommand::undo(Project& project)
{
    for (std::size_t i = steps_.size(); i-- > 0;) steps_[i]->undo(project);
}

unsigned ApplySymbolsCommand::changes() const
{
    return Change::Items | Change::Stairs | Change::Outdoor;
}

Id ApplySymbolsCommand::floorId() const
{
    return floorId_;
}

}

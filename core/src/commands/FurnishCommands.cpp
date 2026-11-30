#include "plynth/core/commands/FurnishCommands.h"

#include <utility>

namespace plynth {

FurnishRoomCommand::FurnishRoomCommand(Id floorId, std::vector<Item> items) : floorId_(std::move(floorId)), items_(std::move(items)) {}

std::vector<Id> FurnishRoomCommand::itemIds() const
{
    std::vector<Id> ids;
    for (const auto& place : placed_) ids.push_back(place->itemId());
    return ids;
}

std::string FurnishRoomCommand::name() const
{
    return "Furnish room";
}

// Places every item. When one is refused the ones before it are taken back and the project is unchanged.
Status FurnishRoomCommand::apply(Project& project)
{
    if (items_.empty()) return fail(ErrorCode::InvalidValue, "There is nothing to place.");
    if (!findFloor(project.plan, floorId_)) return fail(ErrorCode::NotFound, "There is no floor " + floorId_ + ".");
    if (placed_.empty()) {
        for (const Item& item : items_) placed_.push_back(std::make_unique<PlaceItemCommand>(floorId_, item));
    }
    std::size_t done = 0;
    for (; done < placed_.size(); ++done) {
        if (const Status s = placed_[done]->apply(project); !s.ok()) {
            while (done > 0) placed_[--done]->undo(project);
            return s;
        }
    }
    return {};
}

// Takes the items back in the opposite order.
void FurnishRoomCommand::undo(Project& project)
{
    for (std::size_t i = placed_.size(); i > 0; --i) placed_[i - 1]->undo(project);
}

unsigned FurnishRoomCommand::changes() const
{
    return Change::Items;
}

Id FurnishRoomCommand::floorId() const
{
    return floorId_;
}

}

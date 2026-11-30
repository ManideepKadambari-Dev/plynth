#pragma once

#include "../Command.h"
#include "ItemCommands.h"

#include <memory>
#include <string>
#include <vector>

namespace plynth {

// Places the items planFurnishing chose in a room (Furnish.h) as one undo step: one PlaceItemCommand each, so every
// item gets its id and room like any placed item and is fully editable afterwards. Each item must have its room
// set. InvalidValue for an empty list, NotFound for an unknown floor, otherwise as PlaceItemCommand; the floor is
// then unchanged. Changes Items.
class FurnishRoomCommand : public Command {
public:
    FurnishRoomCommand(Id floorId, std::vector<Item> items);

    // The ids of the new items, in the order given. Empty until apply has succeeded once.
    std::vector<Id> itemIds() const;

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    Id floorId_;
    std::vector<Item> items_;
    std::vector<std::unique_ptr<PlaceItemCommand>> placed_;
};

}

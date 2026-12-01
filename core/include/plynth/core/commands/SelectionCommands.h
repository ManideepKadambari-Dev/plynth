#pragma once

#include "../Command.h"
#include "../Selection.h"

#include <memory>
#include <string>
#include <vector>

namespace plynth {

// Changes every selected part (Selection.h) as one undo step, through the ordinary commands of each kind
// (SetWallThicknessCommand, ResizeOpeningCommand, SwapItemAssetCommand and so on), so a part changes exactly as
// it would on its own and every refusal of those commands stands. The first refused part stops the whole change
// and the project is left as it was. InvalidValue for an empty list or a change checkPartChange refuses (and for
// an item asset change with no assetSize), NotFound for a part that is not in the project. Changes what the
// kind changes: Walls, Openings, Items or Rooms.
class BulkChangeCommand : public Command {
public:
    BulkChangeCommand(SelectKind kind, std::vector<PartRef> parts, PartChange change);

    std::string name() const override;
    Status apply(Project& project) override;
    void undo(Project& project) override;
    unsigned changes() const override;
    Id floorId() const override;

private:
    SelectKind kind_;
    std::vector<PartRef> parts_;
    PartChange change_;
    std::unique_ptr<CommandGroup> group_;
};

}

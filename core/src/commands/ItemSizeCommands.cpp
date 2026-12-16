#include "plynth/core/commands/ItemSizeCommands.h"

#include "plynth/core/commands/ItemCommands.h"

namespace plynth {

// One undo step that gives every item of an asset the asset's new size.
std::unique_ptr<Command> updateItemSizesCommand(const Project& project, std::string_view assetId, const ItemSize& size)
{
    auto group = std::make_unique<CommandGroup>("Update sizes");
    for (const Floor& floor : project.plan.floors) {
        for (const Item& item : floor.items) {
            if (isGeneratorItem(item) || item.asset != assetId || itemAssetSize(item) == size) continue;
            group->add(std::make_unique<SwapItemAssetCommand>(item.id, item.asset, size));
        }
    }
    if (group->empty()) return nullptr;
    return group;
}

}

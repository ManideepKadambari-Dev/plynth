#pragma once

#include "../Command.h"

#include <memory>
#include <string_view>

namespace plynth {

// One undo step, named "Update sizes", that gives every asset item of the project using this asset its new size,
// a SwapItemAssetCommand with the same asset for each, in plan order. Null when no item uses the asset or every one
// already has this library size (a size the user chose is kept, see SwapItemAssetCommand). The app runs it after "Front and top" and the CLI after "assets orient --update-items".
std::unique_ptr<Command> updateItemSizesCommand(const Project& project, std::string_view assetId, const ItemSize& size);

}

#pragma once

#include "../BuildProblem.h"
#include "../Plan.h"
#include "../Status.h"
#include "AssetInfo.h"

#include <vector>

namespace plynth {

// A stair's asset as the catalog knows it (StairAssets.h), for the app's stair group, the CLI's "stair set
// --asset" and the build. A stair's look uses the asset's slots and parts like an item's: checkItemSlot and
// checkItemPart (catalog/ItemOverrides.h) check them.

// Sides of a stored size that differ by more than this from the library's are a changed asset, in metres.
inline constexpr double kStairAssetSizeTolerance = 0.001;

// The height of an asset's top step above its bottom, guessed: the highest of its supports (AssetSupports.h)
// whose z is at least half the asset's height, otherwise the asset's height (no supports, or not measured yet).
double guessStairAssetTop(const AssetInfo& info);

// The StairAsset a stair gets when this asset is put on: its id, its size and guessStairAssetTop, with an empty
// look. InvalidValue "The asset oak_stair has no size yet. Refresh it in the Assets window first." when a side of
// its size is not above 0.
struct StairAssetPick {
    Status status;
    StairAsset asset;
};

StairAssetPick stairAssetFor(const AssetInfo& info);

// The catalog problems of an asset stair whose asset is in the library, found by core in step "check", in this
// order: stair_asset_resized (warning: a side of AssetInfo::size differs from StairAsset::size by more than
// kStairAssetSizeTolerance; the plan's size still cuts the hole, "Put the asset on stair s2 again to take its new
// size."), stair_slot_missing (warning: a slot of the look is not in the asset any more; the material is not put
// on) and stair_part_missing (warning: a hidden part is not in the asset any more; none when its parts are
// unknown). Each with the floor, the stair and step kCheckStep.
std::vector<BuildProblem> stairAssetProblems(const Floor& floor, const Stair& stair, const AssetInfo& asset);

}

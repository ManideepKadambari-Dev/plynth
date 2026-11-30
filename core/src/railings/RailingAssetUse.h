#pragma once

#include "plynth/core/BuildParts.h"
#include "plynth/core/BuildProblem.h"
#include "plynth/core/Plan.h"

#include <optional>
#include <vector>

namespace plynth::railing {

// Which of a railing's catalog assets can be used (RailingAssets.h): the size of each one that is in the library,
// not broken and measured, and the problems for the others. Both are empty when the railing names no asset or
// there is no library. The railing maker and the build both ask this, so they always agree.
struct RailingAssetUse {
    std::optional<ItemSize> postSize;
    std::optional<ItemSize> panelSize;
    std::vector<BuildProblem> problems;
};

RailingAssetUse railingAssetUse(const Floor& floor, const Railing& railing, const PartAssetLookup& lookup);

}

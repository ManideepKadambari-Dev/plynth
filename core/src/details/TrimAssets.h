#pragma once

#include "plynth/core/BuildParts.h"
#include "plynth/core/Plan.h"
#include "plynth/core/Trim.h"

#include <vector>

namespace plynth::detailassets {

// What putting the detail assets on a floor's trim gave.
struct TrimAssetSwap {
    std::vector<PartAssetPlacement> placements;
    std::vector<BuildProblem> problems;
};

// Puts the catalog assets the plan's details set for skirting, cornices, sills and casings on a floor's trim
// (ArchDetails.h), changing trim in place. Skirting, cornices and sills take their asset by Run along every straight
// piece at least kMinPartAssetScale times the asset's width long; shorter pieces, such as the return beside a door,
// keep Plynth's own profile so no copy is squashed. A casing takes its asset by Box round the casing of each face of
// each door. When the asset cannot be used, Plynth's trim is kept whole and the problem says why. A kind left with no
// sweep is removed. input.floors and input.floorIndex give the floor's build.
TrimAssetSwap swapTrimAssets(const PartInput& input, const PlanDetails& details, std::vector<TrimBuild>& trim);

}

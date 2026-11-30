#pragma once

#include "BuildGeometry.h"
#include "OpeningAssets.h"
#include "Plan.h"
#include "Railings.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Catalog assets repeated along a railing (Plan.h, Railing::postAsset and panelAsset, plan format 9).
//
// Posts: one copy of postAsset at every post place of the railing's style rules (Railings.h, at most
// kRailingPostSpacing apart), standing on the railing's foot, its front facing the run's right side, its height
// stretched to the railing's height, width and depth kept. The style's Post pieces are left out.
// Panels: each gap between two posts of a run gets n = max(1, round(gap / panel width)) copies of panelAsset side
// by side, each stretched along the run to gap / n and to the railing's height, depth kept, its front facing the
// run's right side. The style's Infill and Glass pieces are left out; its rails and shoe stay. When only
// panelAsset is set, the post places still divide the run, with the style's own posts.
//
// The railing maker (order 30) gives these placements; the build lists the assets with the items' assets and the
// worker places each one like an opening asset, object <floor>_<railing>_Post_<NN> or _Panel_<NN> (NN from 01 in
// run order). The railing's collision stays its thin box per run. Problems: missing_asset and asset_broken
// (errors, object the railing; the style's own pieces are built instead), asset_unmeasured (warning: the asset has
// no size yet; the style's pieces are built).
//
// Build job, each floor (schema/blender-job-railing-assets.schema.json), left out when empty:
//   "railing_assets": [{"railing": "rl7k3q9xm2", "role": "post" | "panel", "object": "f1_rl7k3q9xm2_Post_01",
//                       "asset": "baluster", "location": [x, y, z], "rotation_z", "scale": [x, y, z]}]

enum class RailingAssetRole { Post, Panel };

struct RailingAssetPlacement {
    Id railing;
    RailingAssetRole role = RailingAssetRole::Post;
    std::string object;
    OpeningAssetBuild build; // asset, location, rotation and scale as for an opening asset

    bool operator==(const RailingAssetPlacement&) const = default;
};

// The placements of one railing of a floor by the rules above, given the sizes of its assets (empty size: that
// asset is not used). levels are the floors' levels (floorElevations).
std::vector<RailingAssetPlacement> railingAssetPlacements(const Plan& plan, const Floor& floor, const Railing& railing,
                                                          const std::vector<double>& levels,
                                                          const std::optional<ItemSize>& postSize,
                                                          const std::optional<ItemSize>& panelSize);

// The name used in the job for a role: "post" or "panel".
std::string_view railingAssetRoleName(RailingAssetRole role);

}

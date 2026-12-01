#include "plynth/core/catalog/StairAssetInfo.h"

#include "plynth/core/catalog/ItemOverrides.h"

#include <algorithm>
#include <cmath>

namespace plynth {

namespace {

// A warning found before Blender starts.
BuildProblem stairProblem(std::string code, std::string message, const Floor& floor, const Stair& stair)
{
    BuildProblem p;
    p.code = std::move(code);
    p.severity = BuildSeverity::Warning;
    p.message = std::move(message);
    p.floor = floor.id;
    p.object = stair.id;
    p.step = std::string(kCheckStep);
    return p;
}

// Says whether a side of the library's size is not above 0.
bool unmeasured(const AssetSize& size)
{
    const auto bad = [](double side) { return !(std::isfinite(side) && side > 0.0); };
    return bad(size.width) || bad(size.depth) || bad(size.height);
}

}

// Guesses the top step from the highest flat place in the upper half of the asset.
double guessStairAssetTop(const AssetInfo& info)
{
    const double height = info.size.height;
    double best = 0.0;
    if (info.supports) {
        for (const AssetSupport& support : *info.supports) {
            if (support.z >= height / 2 && support.z <= height + 1e-9) best = std::max(best, support.z);
        }
    }
    return best > 0.0 ? best : height;
}

// Makes the stair asset for a library asset.
StairAssetPick stairAssetFor(const AssetInfo& info)
{
    StairAssetPick pick;
    if (unmeasured(info.size)) {
        pick.status = fail(ErrorCode::InvalidValue,
                           "The asset " + info.id + " has no size yet. Refresh it in the Assets window first.");
        return pick;
    }
    pick.asset.id = info.id;
    pick.asset.size = {info.size.width, info.size.depth, info.size.height};
    pick.asset.top = guessStairAssetTop(info);
    return pick;
}

// The warnings about an asset stair that the library can explain.
std::vector<BuildProblem> stairAssetProblems(const Floor& floor, const Stair& stair, const AssetInfo& asset)
{
    std::vector<BuildProblem> out;
    if (!stair.asset) return out;
    const StairAsset& own = *stair.asset;
    const bool resized = std::fabs(asset.size.width - own.size.width) > kStairAssetSizeTolerance ||
                         std::fabs(asset.size.depth - own.size.depth) > kStairAssetSizeTolerance ||
                         std::fabs(asset.size.height - own.size.height) > kStairAssetSizeTolerance;
    if (resized) {
        out.push_back(stairProblem("stair_asset_resized",
                                   "The asset " + own.id + " of stair " + stair.id +
                                       " has a new size in the library. Put the asset on stair " + stair.id +
                                       " again to take its new size.",
                                   floor, stair));
    }
    for (const ItemMaterial& m : own.materials) {
        if (checkItemSlot(asset, m.slot).ok()) continue;
        out.push_back(stairProblem("stair_slot_missing",
                                   "Stair " + stair.id + " puts a material on " + m.slot + ", which the asset " + own.id +
                                       " does not have any more, so the slot keeps its own material.",
                                   floor, stair));
    }
    if (!asset.parts) return out;
    for (const std::string& part : own.hiddenParts) {
        if (checkItemPart(asset, part).ok()) continue;
        out.push_back(stairProblem("stair_part_missing",
                                   "Stair " + stair.id + " hides the part " + part + ", which the asset " + own.id +
                                       " does not have any more.",
                                   floor, stair));
    }
    return out;
}

}

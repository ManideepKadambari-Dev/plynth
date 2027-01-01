#include "plynth/core/native/NativeKit.h"

#include "plynth/core/Build.h"
#include "plynth/core/catalog/AssetCatalog.h"
#include "plynth/core/catalog/MaterialCatalog.h"

#include <algorithm>
#include <set>

namespace plynth {

// The build plan the kit is cut from. Only the stairs look their assets up, so a stair made from a library asset gets no
// steps of its own beside it, and the openings keep the sizes of the plan.
BuildPlan kitBuildPlan(const Project& project, const BuildAssetSource& assets, const BuildMaterialSource& materials)
{
    std::set<std::string> stairs;
    for (const Floor& floor : project.plan.floors) {
        for (const Stair& stair : floor.stairs) {
            if (stair.asset) stairs.insert(stair.asset->id);
        }
    }
    if (!assets || stairs.empty()) return makeBuildPlan(project, BuildAssetSource{}, materials);
    const BuildAssetSource onlyStairs = [&](std::string_view id) -> std::optional<BuildAssetState> {
        return stairs.count(std::string(id)) != 0 ? assets(id) : std::nullopt;
    };
    return makeBuildPlan(project, onlyStairs, materials);
}

NativeKitPlan planNativeKit(const Project& boundsSource, const std::optional<LibraryPaths>& library)
{
    NativeKitPlan out;
    if (!library) {
        out.skipped = "No library is set, so the kit was left out.";
        return out;
    }
    Status opened;
    const std::unique_ptr<MaterialCatalog> catalog = MaterialCatalog::open(*library, opened);
    if (!catalog) {
        out.skipped = "The library materials could not be opened, so the kit was left out.";
        return out;
    }
    Status assetsOpened;
    const std::unique_ptr<AssetCatalog> assets = AssetCatalog::open(*library, assetsOpened);
    const BuildPlan plan = kitBuildPlan(boundsSource, assets ? buildAssetSourceFor(*assets) : BuildAssetSource{},
                                        buildMaterialSourceFor(*catalog));
    const auto bad = std::find_if(plan.problems.begin(), plan.problems.end(),
                                  [](const BuildProblem& problem) { return problem.code == "opening_does_not_fit"; });
    if (bad != plan.problems.end()) {
        out.skipped = "The kit was left out because opening " + bad->object + " cannot be built. " + bad->message;
    } else if (std::any_of(plan.floors.begin(), plan.floors.end(), [](const FloorBuild& floor) {
                   return std::any_of(floor.openings.begin(), floor.openings.end(),
                                      [](const OpeningBuild& opening) { return opening.curve.has_value(); });
               })) {
        out.skipped = "The kit was left out because a door or window stands in a curved wall, and the kit's pieces keep their openings flat.";
    } else if (boundsSource.plan.ruin) {
        out.skipped = "The kit was left out because the plan is a ruin, and the kit's walls have no breaks.";
    } else {
        ModularKit kit = modularKit(boundsSource, plan, KitKinds{true, true});
        if (kit.pieces.empty()) {
            out.skipped = "The plan has no walls, so there is no kit to make.";
        } else {
            out.kit = std::move(kit);
        }
    }
    return out;
}

}

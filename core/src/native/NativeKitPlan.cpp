#include "plynth/core/native/NativeKit.h"

#include "plynth/core/Build.h"
#include "plynth/core/catalog/MaterialCatalog.h"

#include <algorithm>

namespace plynth {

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
    const BuildPlan plan = makeBuildPlan(boundsSource, BuildAssetSource{}, buildMaterialSourceFor(*catalog));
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

#include "plynth/core/PartAssets.h"
#include "plynth/core/SplitLevels.h"

#include <memory>

namespace plynth {

namespace {

// The steps at a door between two room levels (SplitLevels.h) take one asset in place of Plynth's steps, fitted over
// the whole run. Its id is the opening's, and only an opening that joins two levels offers it.
class LevelStepAssetHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "level_step"; }

    std::vector<PartAssetRole> roles() const override { return {{"level_step", PartAssetFit::Box, "stair", "Door steps"}}; }

    // The asset of the steps of an opening of any floor that joins two levels.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "level_step") return nullptr;
        for (Floor& floor : plan.floors) {
            for (Opening& opening : floor.openings) {
                if (opening.id != partId) continue;
                for (const DoorStep& step : doorSteps(floor)) {
                    if (step.opening == partId) return &opening.stepsAsset;
                }
                return nullptr;
            }
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<LevelStepAssetHost>());

}

}

#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// Lifts (StairCores.h): the door on each floor and the car of a stair core of kind lift, on the core's id.
class StairCoreHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "stair_core"; }

    std::vector<PartAssetRole> roles() const override
    {
        return {{"lift_door", PartAssetFit::Box, "door", "Lift doors"}, {"car", PartAssetFit::Box, "lift", "Lift car"}};
    }

    // The asset field of a lift; null for a core that is not a lift.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        StairCore* core = findStairCore(plan, partId);
        if (!core || core->kind != CoreKind::Lift) return nullptr;
        if (role == "lift_door") return &core->liftDoorAsset;
        if (role == "car") return &core->carAsset;
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<StairCoreHost>());

}

}

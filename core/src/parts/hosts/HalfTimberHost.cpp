#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// Half-timber framing (HalfTimber.h): one asset per bay of the framed face, on the wall's id.
class HalfTimberHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "half_timber"; }

    std::vector<PartAssetRole> roles() const override { return {{"bay", PartAssetFit::Panel, "trim", "Timber bays"}}; }

    // The bay asset of a wall's framing. A wall without framing has none.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "bay") return nullptr;
        for (Floor& floor : plan.floors) {
            Wall* wall = findWall(floor, partId);
            if (!wall) continue;
            if (!wall->halfTimber) return nullptr;
            return &wall->halfTimber->asset;
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<HalfTimberHost>());

}

}

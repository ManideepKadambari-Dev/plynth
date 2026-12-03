#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// The grating of a light well takes one asset over the well's top. Only a well with a grating offers it, or one that
// still has an asset so it can be taken off.
class LightWellAssetHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "light_well"; }

    std::vector<PartAssetRole> roles() const override { return {{"grating", PartAssetFit::Box, "grating", "Grating"}}; }

    // The grating asset of a light well of any floor.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "grating") return nullptr;
        for (Floor& floor : plan.floors) {
            for (LightWell& well : floor.lightWells) {
                if (well.id != partId) continue;
                return well.grating || well.gratingAsset ? &well.gratingAsset : nullptr;
            }
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<LightWellAssetHost>());

}

}

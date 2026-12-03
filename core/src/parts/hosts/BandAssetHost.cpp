#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// Bands and cornices take one asset repeated along every straight piece.
class BandAssetHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "band"; }

    std::vector<PartAssetRole> roles() const override { return {{"band", PartAssetFit::Run, "trim", "Band"}}; }

    // The asset of a band or cornice of any floor.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "band") return nullptr;
        for (Floor& floor : plan.floors) {
            for (FacadeBand& band : floor.bands) {
                if (band.id == partId) return &band.asset;
            }
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<BandAssetHost>());

}

}

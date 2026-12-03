#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// The surround of an opening takes one asset round the opening's outer outline. Its id is the opening's, and only
// an opening with a surround offers it.
class SurroundAssetHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "surround"; }

    std::vector<PartAssetRole> roles() const override { return {{"surround", PartAssetFit::Box, "trim", "Surround"}}; }

    // The asset of the surround of an opening of any floor.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "surround") return nullptr;
        for (Floor& floor : plan.floors) {
            for (Opening& opening : floor.openings) {
                if (opening.id != partId) continue;
                return opening.surround ? &opening.surround->asset : nullptr;
            }
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<SurroundAssetHost>());

}

}

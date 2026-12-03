#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// Bay windows take one asset in place of the whole bay.
class BayWindowAssetHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "bay_window"; }

    std::vector<PartAssetRole> roles() const override { return {{"bay", PartAssetFit::Box, "window", "Bay window"}}; }

    // The asset of a bay window for the role "bay".
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "bay") return nullptr;
        for (Floor& floor : plan.floors) {
            if (BayWindow* bay = findBayWindow(floor, partId)) return &bay->asset;
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<BayWindowAssetHost>());

}

}

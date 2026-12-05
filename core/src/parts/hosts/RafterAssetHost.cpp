#include "plynth/core/PartAssets.h"
#include "plynth/core/commands/RoofEaveCommands.h"

#include <memory>

namespace plynth {

namespace {

// Exposed rafters take one asset for every rafter, on the roof default ("roof"), a roof section or a canopy, while
// that roof has rafters.
class RafterAssetHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "rafters"; }

    std::vector<PartAssetRole> roles() const override { return {{"rafter", PartAssetFit::Box, "beam", "Rafters"}}; }

    // The rafter asset of the roof the id names, when it has rafters.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "rafter") return nullptr;
        RoofSettings* settings = roofSettingsOf(plan, partId);
        if (!settings || !settings->rafters) return nullptr;
        return &settings->rafters->asset;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<RafterAssetHost>());

}

}

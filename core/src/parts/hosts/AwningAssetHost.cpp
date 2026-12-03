#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// Awnings take one asset over their span, projection and drop.
class AwningAssetHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "awning"; }

    std::vector<PartAssetRole> roles() const override { return {{"awning", PartAssetFit::Box, "awning", "Awning"}}; }

    // The asset of an awning of any floor.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "awning") return nullptr;
        for (Floor& floor : plan.floors) {
            for (Awning& awning : floor.awnings) {
                if (awning.id == partId) return &awning.asset;
            }
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<AwningAssetHost>());

}

}

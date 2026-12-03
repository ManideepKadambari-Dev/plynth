#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// A corner window takes an asset in place of the post at its corner.
class CornerPostAssetHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "corner_post"; }

    std::vector<PartAssetRole> roles() const override { return {{"corner_post", PartAssetFit::Post, "column", "Corner post"}}; }

    // The corner post asset of an opening that is a corner window, for the role "corner_post".
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "corner_post") return nullptr;
        for (Floor& floor : plan.floors) {
            Opening* opening = findOpening(floor, partId);
            if (opening && opening->corner) return &opening->cornerPostAsset;
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<CornerPostAssetHost>());

}

}

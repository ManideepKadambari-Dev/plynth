#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// The guard rail round a floor void (FloorVoids.h): one asset at every post place, one in each gap between posts.
class FloorVoidAssetHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "floor_void"; }

    std::vector<PartAssetRole> roles() const override
    {
        return {{"post", PartAssetFit::Post, "railing", "Rail posts"}, {"panel", PartAssetFit::Panel, "railing", "Rail panels"}};
    }

    // The post or panel asset of a void of any floor.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "post" && role != "panel") return nullptr;
        for (Floor& floor : plan.floors) {
            FloorVoid* found = findFloorVoid(floor, partId);
            if (!found) continue;
            return role == "post" ? &found->postAsset : &found->panelAsset;
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<FloorVoidAssetHost>());

}

}

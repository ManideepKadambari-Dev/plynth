#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// A decal (Decal in Plan.h) takes one asset in its place, fitted to the decal's width and height. Its id is the decal's.
class DecalAssetHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "decal"; }

    std::vector<PartAssetRole> roles() const override { return {{"decal", PartAssetFit::Box, "decal", "Decal"}}; }

    // The asset of a decal of any floor.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "decal") return nullptr;
        for (Floor& floor : plan.floors) {
            if (Decal* found = findDecal(floor, partId)) return &found->asset;
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<DecalAssetHost>());

}

}

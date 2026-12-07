#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// A ceiling fixture set takes one asset that stands at every fixture.
class CeilingFixtureHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "ceiling_fixture"; }

    std::vector<PartAssetRole> roles() const override
    {
        return {{"fixture", PartAssetFit::Box, "lamp", "Each fixture"}};
    }

    // The asset of a fixture set of any floor.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "fixture") return nullptr;
        for (Floor& floor : plan.floors) {
            if (FixtureSet* set = findFixtureSet(floor, partId)) return &set->asset;
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<CeilingFixtureHost>());

}

}

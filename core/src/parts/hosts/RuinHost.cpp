#include "plynth/core/PartAssets.h"
#include "plynth/core/Ruins.h"

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace plynth {

namespace {

// The rubble of a ruin (Ruins.h): one role, "rubble", on the part id "ruin", fitted once at every heap.
class RuinHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "ruin"; }

    std::vector<PartAssetRole> roles() const override
    {
        return {PartAssetRole{"rubble", PartAssetFit::Scatter, "rubble", "Rubble"}};
    }

    // The rubble asset of the plan's ruin. Null without a ruin.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (partId != kRuinPartId || role != "rubble" || !plan.ruin) return nullptr;
        return &plan.ruin->rubbleAsset;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<RuinHost>());

}

}

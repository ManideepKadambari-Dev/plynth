#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// The pattern of a jali screen (JaliFill in Plan.h) takes one asset in place of the panel, fitted over the opening. Its
// id is the opening's, and only an opening with a jali pattern offers it.
class JaliAssetHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "jali"; }

    std::vector<PartAssetRole> roles() const override { return {{"jali", PartAssetFit::Box, "screen", "Jali panel"}}; }

    // The asset of the jali pattern of an opening of any floor.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "jali") return nullptr;
        for (Floor& floor : plan.floors) {
            for (Opening& opening : floor.openings) {
                if (opening.id != partId) continue;
                return opening.jali ? &opening.jali->asset : nullptr;
            }
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<JaliAssetHost>());

}

}

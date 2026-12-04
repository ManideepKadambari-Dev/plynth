#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// Pergolas take one asset for the whole pergola and one for its posts.
class PergolaAssetHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "pergola"; }

    std::vector<PartAssetRole> roles() const override
    {
        return {{"pergola", PartAssetFit::Box, "pergola", "Whole pergola"}, {"post", PartAssetFit::Post, "column", "Posts"}};
    }

    // The asset of a pergola of any floor.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        for (Floor& floor : plan.floors) {
            for (Pergola& pergola : floor.pergolas) {
                if (pergola.id != partId) continue;
                if (role == "pergola") return &pergola.asset;
                if (role == "post") return &pergola.postAsset;
                return nullptr;
            }
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<PergolaAssetHost>());

}

}

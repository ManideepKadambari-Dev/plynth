#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// Curtain walls (CurtainWalls.h): the mullions and the glass panels of a curtain wall, on the wall's id.
class CurtainWallHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "curtain_wall"; }

    std::vector<PartAssetRole> roles() const override
    {
        return {{"mullion", PartAssetFit::Run, "window", "Mullions"}, {"panel", PartAssetFit::Panel, "window", "Glass panels"}};
    }

    // The asset field of a curtain wall's grid. A curtain wall with no grid yet is given the default grid.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "mullion" && role != "panel") return nullptr;
        for (Floor& floor : plan.floors) {
            Wall* wall = findWall(floor, partId);
            if (!wall) continue;
            if (wall->kind != WallKind::Curtain) return nullptr;
            if (!wall->curtain) wall->curtain = CurtainGrid{};
            return role == "mullion" ? &wall->curtain->mullionAsset : &wall->curtain->panelAsset;
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<CurtainWallHost>());

}

}

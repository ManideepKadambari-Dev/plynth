#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// A room's false ceiling takes one asset over the whole room.
class FalseCeilingHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "false_ceiling"; }

    std::vector<PartAssetRole> roles() const override
    {
        return {{"false_ceiling", PartAssetFit::Box, "decor", "False ceiling"}};
    }

    // The asset of the false ceiling of a room of any floor. Null when the room has no false ceiling.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "false_ceiling") return nullptr;
        for (Floor& floor : plan.floors) {
            for (Room& room : floor.rooms) {
                if (room.id == partId) return room.falseCeiling ? &room.falseCeiling->asset : nullptr;
            }
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<FalseCeilingHost>());

}

}

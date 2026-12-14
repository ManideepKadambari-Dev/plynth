#include "plynth/core/LightPlan.h"

#include <memory>

namespace plynth {

namespace {

// Downlights over the whole kitchen, pendants over a table or an island, and a light bar over each unit against a wall for the counter.
class KitchenRule final : public LightPlanRule {
public:
    std::string_view id() const override { return "kitchen"; }
    std::string_view name() const override { return "Kitchen"; }
    int sortKey() const override { return 20; }
    std::vector<std::string> roomTypes() const override { return {"kitchen"}; }
    double lux() const override { return 300.0; }
    double kelvin() const override { return 3000.0; }
    void place(RoomLighting& room) const override
    {
        room.addMainGrid("downlight", lux(), "ceiling_light");
        room.addPendantsOver({"table", "kitchen_unit"}, "pendant");
        room.addAbove({"kitchen_unit"}, "cabinet_strip", kCabinetStripHeight);
    }
};

const LightPlanRuleRegistrar registrar(std::make_unique<KitchenRule>());

}

}

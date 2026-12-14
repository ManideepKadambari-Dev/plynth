#include "plynth/core/LightPlan.h"

#include <memory>

namespace plynth {

namespace {

// Soft general light from downlights, a floor lamp by each sofa and armchair for reading, and spots on shelves and decor.
class LivingRule final : public LightPlanRule {
public:
    std::string_view id() const override { return "living"; }
    std::string_view name() const override { return "Living room"; }
    int sortKey() const override { return 10; }
    std::vector<std::string> roomTypes() const override { return {"living"}; }
    double lux() const override { return 150.0; }
    double kelvin() const override { return 2700.0; }
    void place(RoomLighting& room) const override
    {
        room.addMainGrid("downlight", lux(), "ceiling_light");
        room.addBeside({"sofa", "armchair"}, "floor_lamp");
        room.addAimedAt({"shelf", "decor"}, "accent_spot");
    }
};

const LightPlanRuleRegistrar registrar(std::make_unique<LivingRule>());

}

}

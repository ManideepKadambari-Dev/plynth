#include "plynth/core/LightPlan.h"

#include <memory>

namespace plynth {

namespace {

// Low glare downlights and low step lights along the walls that stay on, dim, at night.
class HallRule final : public LightPlanRule {
public:
    std::string_view id() const override { return "hall"; }
    std::string_view name() const override { return "Hall"; }
    int sortKey() const override { return 60; }
    std::vector<std::string> roomTypes() const override { return {"hall"}; }
    double lux() const override { return 100.0; }
    double kelvin() const override { return 2700.0; }
    void place(RoomLighting& room) const override
    {
        room.addMainGrid("downlight", lux(), "ceiling_light");
        room.addAlongWalls("step_light", kStepLightHeight, kStepLightSpacing, LightRole::Accent);
    }
};

const LightPlanRuleRegistrar registrar(std::make_unique<HallRule>());

}

}

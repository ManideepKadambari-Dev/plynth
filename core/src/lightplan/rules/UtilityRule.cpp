#include "plynth/core/LightPlan.h"

#include <memory>

namespace plynth {

namespace {

// Bright cool light for working rooms such as a utility room, laundry or garage.
class UtilityRule final : public LightPlanRule {
public:
    std::string_view id() const override { return "utility"; }
    std::string_view name() const override { return "Utility room"; }
    int sortKey() const override { return 90; }
    std::vector<std::string> roomTypes() const override { return {"utility", "laundry", "garage"}; }
    double lux() const override { return 300.0; }
    double kelvin() const override { return 4000.0; }
    void place(RoomLighting& room) const override
    {
        room.addMainGrid("downlight", lux(), "ceiling_light");
    }
};

const LightPlanRuleRegistrar registrar(std::make_unique<UtilityRule>());

}

}

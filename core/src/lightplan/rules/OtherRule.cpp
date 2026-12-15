#include "plynth/core/LightPlan.h"

#include <memory>

namespace plynth {

namespace {

// General light only, for every room type no other rule names.
class OtherRule final : public LightPlanRule {
public:
    std::string_view id() const override { return "other"; }
    std::string_view name() const override { return "Any other room"; }
    int sortKey() const override { return 1000; }
    std::vector<std::string> roomTypes() const override { return {}; }
    double lux() const override { return 150.0; }
    double kelvin() const override { return 3000.0; }
    void place(RoomLighting& room) const override
    {
        room.addMainGrid("downlight", lux(), "ceiling_light");
    }
};

const LightPlanRuleRegistrar registrar(std::make_unique<OtherRule>());

}

}
